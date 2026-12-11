#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>


// RAM file system with power-cut injection, for tests only. It implements IFileSystem, and keeps the contract the database relies on
// (design section 5): data appended and then synced is durable, and data appended but not synced may, after power loss, be missing,
// partial or garbage.
//
// Every media call is one I/O step: Open, Read, Write, Sync, Close, Stat and Remove. Seek moves a position and costs no step. ArmPowerCutAfter(n)
// cuts power at the n-th step after arming: that call and every later one fails with ioError until RestorePower. The files are left as a
// power cut can leave them:
//  - synced bytes always survive;
//  - unsynced appended bytes are kept, dropped, cut at a random length, or replaced by garbage;
//  - a truncating open that was not synced leaves the old content or the new content, possibly cut or garbage;
//  - a file created and not synced may be missing;
//  - a remove in progress is done or not done.
// Garbage comes from the contents of removed files when there are any, which is how a reused cluster looks on FatFS: old bytes with valid
// checksums.
//
// Writes always append: the database writes its files in order, and this double keeps only what that order can produce.


namespace EBDB::Test {


class FaultInjectingFileSystem final : public IFileSystem {
private:
	struct StoredFile {
		std::vector<uint8> content;
		std::size_t syncedLength = 0;
		bool creationPending = false;
		bool truncationPending = false;
		std::vector<uint8> durableBeforeTruncation;
	};

	struct OpenFile {
		std::string name;
		OpenMode mode = OpenMode::read;
		std::size_t position = 0;
	};

	enum class StepOutcome {
		run,
		powerOff,
		cutNow,
	};

	using FileMap = std::map<std::string, StoredFile, std::less<>>;

	FileMap files;
	std::map<uint16, OpenFile> openFiles;
	std::vector<std::vector<uint8>> removedContents;
	std::mt19937_64 random;
	uint64 stepCount = 0;
	uint64 cutStep = 0;
	bool cutArmed = false;
	bool powerIsOff = false;
	uint16 nextHandleIndex = 0;
	std::size_t listingCursor = 0;


public:
	// Test setup: while set, every removal fails with ioError and removes nothing.
	bool refuseRemovals = false;


	inline explicit FaultInjectingFileSystem(uint64 randomSeed) :
		random(randomSeed)
	{
	}


	// Cuts power at the step that is stepsFromNow steps after this call. stepsFromNow must be at least 1.
	inline void ArmPowerCutAfter(uint64 stepsFromNow) {
		cutStep = stepCount + stepsFromNow;
		cutArmed = true;
	}


	inline void DisarmPowerCut() {
		cutArmed = false;
	}


	// Steps left before the armed cut, or zero when no cut is armed.
	inline uint64 StepsUntilArmedCut() const {
		if (!cutArmed) {
			return 0;
		}
		return cutStep - stepCount;
	}


	// Cuts power now, as if the device lost power between two calls.
	inline void CutPowerNow() {
		if (!powerIsOff) {
			CutPower();
		}
	}


	// Brings the device back. Handles opened before the cut are gone; the files hold what survived.
	inline void RestorePower() {
		powerIsOff = false;
		cutArmed = false;
	}


	inline bool PowerIsOff() const {
		return powerIsOff;
	}


	inline uint64 StepCount() const {
		return stepCount;
	}


	// Test inspection: the bytes the file currently holds, or an empty vector when it does not exist.
	inline std::vector<uint8> ContentOf(std::string_view name) const {
		const auto found = files.find(name);
		if (found == files.end()) {
			return {};
		}
		return found->second.content;
	}


	// Test setup: makes the file hold exactly these bytes and marks them synced.
	inline void SetContent(std::string_view name, std::span<const uint8> content) {
		StoredFile& stored = files[std::string(name)];
		stored.content.assign(content.begin(), content.end());
		stored.syncedLength = stored.content.size();
		stored.creationPending = false;
		stored.truncationPending = false;
		stored.durableBeforeTruncation.clear();
	}


	inline ResultStatus Mount(IBlockDevice& volume, MountOptions options) override {
		(void)volume;
		(void)options;
		return ResultStatus::notSupported;
	}


	inline ResultStatus Unmount() override {
		return ResultStatus::notSupported;
	}


	inline FileSystemType Type() const override {
		return FileSystemType::unknown;
	}


	inline ResultStatus Open(std::string_view path, OpenMode mode, FileHandle& handle) override {
		const StepOutcome outcome = Step();
		if (outcome != StepOutcome::run) {
			ResolveCut(outcome);
			return ResultStatus::ioError;
		}
		if (!HasMode(mode, OpenMode::read) && !HasMode(mode, OpenMode::write)) {
			return ResultStatus::invalidArgument;
		}
		if (files.find(path) == files.end()) {
			if (!HasMode(mode, OpenMode::create)) {
				return ResultStatus::noSuchFileOrDirectory;
			}
			StoredFile created;
			created.creationPending = true;
			files.emplace(std::string(path), std::move(created));
		} else if (HasMode(mode, OpenMode::truncate)) {
			StoredFile& stored = files.find(path)->second;
			if (!stored.truncationPending) {
				// Until it is synced, the truncation may or may not have happened: keep the durable bytes it would undo.
				stored.durableBeforeTruncation.assign(
					stored.content.begin(),
					stored.content.begin() + static_cast<std::ptrdiff_t>(stored.syncedLength));
				stored.truncationPending = true;
			}
			stored.content.clear();
			stored.syncedLength = 0;
		}

		OpenFile open;
		open.name = std::string(path);
		open.mode = mode;
		open.position = 0;
		handle = FileHandle {nextHandleIndex, 1};
		openFiles[nextHandleIndex] = open;
		nextHandleIndex = static_cast<uint16>(nextHandleIndex + 1U);
		return ResultStatus::ok;
	}


	inline ResultStatus Read(FileHandle handle, std::span<uint8> data, std::size_t& bytesRead) override {
		bytesRead = 0;
		const StepOutcome outcome = Step();
		if (outcome != StepOutcome::run) {
			ResolveCut(outcome);
			return ResultStatus::ioError;
		}
		OpenFile* open = FindOpen(handle);
		if (open == nullptr) {
			return ResultStatus::badFileNumber;
		}
		StoredFile* stored = FindStoredFile(*open);
		if (stored == nullptr) {
			return ResultStatus::noSuchFileOrDirectory;
		}
		if (open->position >= stored->content.size()) {
			return ResultStatus::ok;
		}
		const std::size_t available = stored->content.size() - open->position;
		const std::size_t count = std::min(available, data.size());
		std::copy_n(stored->content.begin() + static_cast<std::ptrdiff_t>(open->position), count, data.begin());
		open->position += count;
		bytesRead = count;
		return ResultStatus::ok;
	}


	inline ResultStatus Write(FileHandle handle, std::span<const uint8> data, std::size_t& bytesWritten) override {
		bytesWritten = 0;
		const StepOutcome outcome = Step();
		if (outcome != StepOutcome::run) {
			ResolveCut(outcome);
			return ResultStatus::ioError;
		}
		OpenFile* open = FindOpen(handle);
		if (open == nullptr) {
			return ResultStatus::badFileNumber;
		}
		if (!HasMode(open->mode, OpenMode::write)) {
			return ResultStatus::readOnly;
		}
		StoredFile* stored = FindStoredFile(*open);
		if (stored == nullptr) {
			return ResultStatus::noSuchFileOrDirectory;
		}
		stored->content.insert(stored->content.end(), data.begin(), data.end());
		open->position = stored->content.size();
		bytesWritten = data.size();
		return ResultStatus::ok;
	}


	inline ResultStatus Seek(FileHandle handle, int64 offset, SeekOrigin origin, uint64& position) override {
		position = 0;
		if (powerIsOff) {
			return ResultStatus::ioError;
		}
		OpenFile* open = FindOpen(handle);
		if (open == nullptr) {
			return ResultStatus::badFileNumber;
		}
		StoredFile* stored = FindStoredFile(*open);
		if (stored == nullptr) {
			return ResultStatus::noSuchFileOrDirectory;
		}
		int64 base = 0;
		if (origin == SeekOrigin::current) {
			base = static_cast<int64>(open->position);
		} else if (origin == SeekOrigin::end) {
			base = static_cast<int64>(stored->content.size());
		}
		const int64 target = base + offset;
		if (target < 0) {
			return ResultStatus::outOfRange;
		}
		open->position = static_cast<std::size_t>(target);
		position = static_cast<uint64>(target);
		return ResultStatus::ok;
	}


	inline ResultStatus Close(FileHandle handle) override {
		const StepOutcome outcome = Step();
		if (outcome != StepOutcome::run) {
			ResolveCut(outcome);
			return ResultStatus::ioError;
		}
		if (openFiles.erase(handle.index) == 0) {
			return ResultStatus::badFileNumber;
		}
		return ResultStatus::ok;
	}


	inline ResultStatus Sync(FileHandle handle) override {
		const StepOutcome outcome = Step();
		if (outcome != StepOutcome::run) {
			ResolveCut(outcome);
			return ResultStatus::ioError;
		}
		OpenFile* open = FindOpen(handle);
		if (open == nullptr) {
			return ResultStatus::badFileNumber;
		}
		StoredFile* stored = FindStoredFile(*open);
		if (stored == nullptr) {
			return ResultStatus::noSuchFileOrDirectory;
		}
		stored->syncedLength = stored->content.size();
		stored->creationPending = false;
		stored->truncationPending = false;
		stored->durableBeforeTruncation.clear();
		return ResultStatus::ok;
	}


	inline ResultStatus Stat(std::string_view path, FileStat& stat) override {
		const StepOutcome outcome = Step();
		if (outcome != StepOutcome::run) {
			ResolveCut(outcome);
			return ResultStatus::ioError;
		}
		const auto found = files.find(path);
		if (found == files.end()) {
			return ResultStatus::noSuchFileOrDirectory;
		}
		stat = FileStat {};
		stat.size = found->second.content.size();
		return ResultStatus::ok;
	}


	// The flat namespace of the double has no directories: a listing returns every file, in name order.
	inline ResultStatus OpenDirectory(std::string_view path, DirectoryHandle& handle) override {
		(void)path;
		handle = DirectoryHandle {0, 1};
		listingCursor = 0;
		return ResultStatus::ok;
	}


	inline ResultStatus ReadDirectory(DirectoryHandle handle, DirectoryEntry& entry, std::span<char> name) override {
		(void)handle;
		if (listingCursor >= files.size()) {
			return ResultStatus::notFound;
		}
		FileMap::const_iterator position = files.begin();
		std::advance(position, static_cast<std::ptrdiff_t>(listingCursor));
		listingCursor++;
		const std::string& fileName = position->first;
		const std::size_t room = name.empty() ? 0 : name.size() - 1;
		const std::size_t copied = std::min(fileName.size(), room);
		std::copy_n(fileName.begin(), copied, name.begin());
		if (!name.empty()) {
			name[copied] = '\0';
		}
		entry = DirectoryEntry {};
		entry.size = position->second.content.size();
		entry.nameLength = static_cast<uint32>(fileName.size());
		entry.nameTruncated = fileName.size() > room;
		return ResultStatus::ok;
	}


	inline ResultStatus CloseDirectory(DirectoryHandle handle) override {
		(void)handle;
		return ResultStatus::ok;
	}


	inline ResultStatus Rename(std::string_view from, std::string_view to) override {
		(void)from;
		(void)to;
		return ResultStatus::notSupported;
	}


	inline ResultStatus Remove(std::string_view path) override {
		// A refused removal removes nothing and is not a step: the medium says no, and the power stays on.
		if (refuseRemovals) {
			return ResultStatus::ioError;
		}
		const StepOutcome outcome = Step();
		if (outcome == StepOutcome::powerOff) {
			return ResultStatus::ioError;
		}
		if (outcome == StepOutcome::cutNow) {
			// A removal in progress is either done or not done when the power goes.
			if (RandomBelow(2) == 0) {
				RemoveEntry(path);
			}
			CutPower();
			return ResultStatus::ioError;
		}
		if (files.find(path) == files.end()) {
			return ResultStatus::noSuchFileOrDirectory;
		}
		RemoveEntry(path);
		return ResultStatus::ok;
	}


	inline ResultStatus MakeDirectory(std::string_view path) override {
		(void)path;
		return ResultStatus::notSupported;
	}


	inline ResultStatus RemoveDirectory(std::string_view path) override {
		(void)path;
		return ResultStatus::notSupported;
	}


private:
	inline StepOutcome Step() {
		if (powerIsOff) {
			return StepOutcome::powerOff;
		}
		stepCount += 1;
		if (cutArmed && stepCount == cutStep) {
			cutArmed = false;
			return StepOutcome::cutNow;
		}
		return StepOutcome::run;
	}


	inline void ResolveCut(StepOutcome outcome) {
		if (outcome == StepOutcome::cutNow) {
			CutPower();
		}
	}


	inline void CutPower() {
		powerIsOff = true;
		openFiles.clear();
		for (FileMap::iterator iterator = files.begin(); iterator != files.end();) {
			if (iterator->second.creationPending && RandomBelow(2) == 0) {
				iterator = files.erase(iterator);
			} else {
				ApplyPowerCutTo(iterator);
				++iterator;
			}
		}
	}


	inline void ApplyPowerCutTo(FileMap::iterator file) {
		StoredFile& stored = file->second;
		if (stored.truncationPending) {
			// The truncation is either not durable (old content) or durable with new content, which may itself be cut.
			const uint64 choice = RandomBelow(3);
			if (choice == 0) {
				stored.content = stored.durableBeforeTruncation;
			} else if (choice == 1) {
				stored.content.resize(static_cast<std::size_t>(RandomBelow(stored.content.size() + 1)));
			} else {
				FillGarbage(std::span<uint8>(stored.content), 0);
			}
		} else if (stored.content.size() > stored.syncedLength) {
			const std::size_t unsyncedLength = stored.content.size() - stored.syncedLength;
			const uint64 choice = RandomBelow(4);
			if (choice == 1) {
				stored.content.resize(stored.syncedLength);
			} else if (choice == 2) {
				stored.content.resize(stored.syncedLength + static_cast<std::size_t>(RandomBelow(unsyncedLength)));
			} else if (choice == 3) {
				FillGarbage(std::span<uint8>(stored.content).subspan(stored.syncedLength), stored.syncedLength);
			}
		}
		stored.syncedLength = stored.content.size();
		stored.creationPending = false;
		stored.truncationPending = false;
		stored.durableBeforeTruncation.clear();
	}


	inline void FillGarbage(std::span<uint8> target, std::size_t offsetInFile) {
		constexpr uint64 GarbageByteValues = 256;
		if (!removedContents.empty() && RandomBelow(2) == 0) {
			const std::vector<uint8>& stale = removedContents[static_cast<std::size_t>(RandomBelow(removedContents.size()))];
			if (!stale.empty()) {
				for (std::size_t index = 0; index < target.size(); index++) {
					target[index] = stale[(offsetInFile + index) % stale.size()];
				}
				return;
			}
		}
		for (uint8& value : target) {
			value = static_cast<uint8>(RandomBelow(GarbageByteValues));
		}
	}


	inline uint64 RandomBelow(uint64 upperExclusive) {
		if (upperExclusive == 0) {
			return 0;
		}
		std::uniform_int_distribution<uint64> distribution(0, upperExclusive - 1);
		return distribution(random);
	}


	inline OpenFile* FindOpen(FileHandle handle) {
		if (handle.generation == 0) {
			return nullptr;
		}
		const auto open = openFiles.find(handle.index);
		if (open == openFiles.end()) {
			return nullptr;
		}
		return &open->second;
	}


	inline StoredFile* FindStoredFile(const OpenFile& open) {
		const auto found = files.find(open.name);
		if (found == files.end()) {
			return nullptr;
		}
		return &found->second;
	}


	inline void RemoveEntry(std::string_view name) {
		const auto found = files.find(name);
		if (found == files.end()) {
			return;
		}
		removedContents.push_back(found->second.content);
		files.erase(found);
	}
};


}  // namespace EBDB::Test
