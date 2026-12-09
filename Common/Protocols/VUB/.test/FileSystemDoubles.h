#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>


// Test doubles of IFileSystem, and the helpers of the file sources' tests. ForwardingFileSystem passes every call to a real module, counts
// the seeks and the reads, and can answer the reads with a status of its own. ScriptedFileSystem answers a fixed listing and a fixed Stat,
// for the cases a real module cannot make: a file of 4 GiB, a modified time, or a directory entry named "." or "..".
//
// The listing helper writes the expected bytes of a DirectorySource by hand, so a test does not compare the source with itself.


// The flags of a listing entry, as the format in the wiki gives them.
inline constexpr uint8 ListingFlagDirectory = 0x01;
inline constexpr uint8 ListingFlagTruncated = 0x02;
inline constexpr uint8 ListingFlagHasTime = 0x04;


// The packed modified time of 2026-12-09 13:45:30, in the DOS format: year from 1980 (7 bits), month, day, hour, minute, and seconds
// divided by 2 (5 bits). The value is (46 << 25) | (12 << 21) | (9 << 16) | (13 << 11) | (45 << 5) | 15.
inline constexpr uint32 PackedTime20261209 = 1569287599u;


// The packed modified time of the FAT test images: every entry they write has the date 0x5021 (2020-01-01) and the time 0, so the module
// reports that time for each file and directory. The value is (40 << 25) | (1 << 21) | (1 << 16).
inline constexpr uint32 PackedTimeFatImage = 1344339968u;


class ForwardingFileSystem : public IFileSystem {
public:
	uint32 seekCount = 0;
	uint32 readCount = 0;
	// Not ok: every Read returns this status and reads nothing.
	ResultStatus readStatus = ResultStatus::ok;


private:
	IFileSystem& inner;


public:
	explicit ForwardingFileSystem(IFileSystem& innerFileSystem) :
		inner(innerFileSystem)
	{
	}


	ResultStatus Mount(IBlockDevice& volume, MountOptions options) override {
		return inner.Mount(volume, options);
	}


	ResultStatus Unmount() override {
		return inner.Unmount();
	}


	FileSystemType Type() const override {
		return inner.Type();
	}


	ResultStatus Open(std::string_view path, OpenMode mode, FileHandle& handle) override {
		return inner.Open(path, mode, handle);
	}


	ResultStatus Read(FileHandle handle, std::span<uint8> data, std::size_t& bytesRead) override {
		readCount++;
		if (readStatus != ResultStatus::ok) {
			bytesRead = 0;
			return readStatus;
		}

		return inner.Read(handle, data, bytesRead);
	}


	ResultStatus Write(FileHandle handle, std::span<const uint8> data, std::size_t& bytesWritten) override {
		return inner.Write(handle, data, bytesWritten);
	}


	ResultStatus Seek(FileHandle handle, int64 offset, SeekOrigin origin, uint64& position) override {
		seekCount++;
		return inner.Seek(handle, offset, origin, position);
	}


	ResultStatus Close(FileHandle handle) override {
		return inner.Close(handle);
	}


	ResultStatus Sync(FileHandle handle) override {
		return inner.Sync(handle);
	}


	ResultStatus Stat(std::string_view path, FileStat& stat) override {
		return inner.Stat(path, stat);
	}


	ResultStatus OpenDirectory(std::string_view path, DirectoryHandle& handle) override {
		return inner.OpenDirectory(path, handle);
	}


	ResultStatus ReadDirectory(DirectoryHandle handle, DirectoryEntry& entry, std::span<char> name) override {
		return inner.ReadDirectory(handle, entry, name);
	}


	ResultStatus CloseDirectory(DirectoryHandle handle) override {
		return inner.CloseDirectory(handle);
	}


	ResultStatus Rename(std::string_view from, std::string_view to) override {
		return inner.Rename(from, to);
	}


	ResultStatus Remove(std::string_view path) override {
		return inner.Remove(path);
	}


	ResultStatus MakeDirectory(std::string_view path) override {
		return inner.MakeDirectory(path);
	}


	ResultStatus RemoveDirectory(std::string_view path) override {
		return inner.RemoveDirectory(path);
	}
};


// One entry of a scripted listing: its name, and the entry as the module reports it (its nameLength is set from the name).
struct ScriptedEntry {
	std::string name;
	DirectoryEntry entry;
};


class ScriptedFileSystem : public IFileSystem {
public:
	std::vector<ScriptedEntry> listing;
	// What Stat reports for every path, and whether the path exists.
	FileStat stat;
	bool statFound = true;
	uint32 fileOpens = 0;
	uint32 directoryOpens = 0;
	uint32 openDirectories = 0;
	uint32 peakOpenDirectories = 0;


private:
	std::size_t cursor = 0;


public:
	ResultStatus Mount(IBlockDevice& volume, MountOptions options) override {
		(void)volume;
		(void)options;
		return ResultStatus::notSupported;
	}


	ResultStatus Unmount() override {
		return ResultStatus::notSupported;
	}


	FileSystemType Type() const override {
		return FileSystemType::fat16;
	}


	ResultStatus Open(std::string_view path, OpenMode mode, FileHandle& handle) override {
		(void)path;
		(void)mode;
		fileOpens++;
		handle.index = 0;
		handle.generation = 1;
		return ResultStatus::ok;
	}


	ResultStatus Read(FileHandle handle, std::span<uint8> data, std::size_t& bytesRead) override {
		(void)handle;
		(void)data;
		bytesRead = 0;
		return ResultStatus::notSupported;
	}


	ResultStatus Write(FileHandle handle, std::span<const uint8> data, std::size_t& bytesWritten) override {
		(void)handle;
		(void)data;
		bytesWritten = 0;
		return ResultStatus::notSupported;
	}


	ResultStatus Seek(FileHandle handle, int64 offset, SeekOrigin origin, uint64& position) override {
		(void)handle;
		(void)offset;
		(void)origin;
		position = 0;
		return ResultStatus::notSupported;
	}


	ResultStatus Close(FileHandle handle) override {
		(void)handle;
		return ResultStatus::ok;
	}


	ResultStatus Sync(FileHandle handle) override {
		(void)handle;
		return ResultStatus::notSupported;
	}


	ResultStatus Stat(std::string_view path, FileStat& result) override {
		(void)path;
		if (!statFound) {
			return ResultStatus::noSuchFileOrDirectory;
		}

		result = stat;
		return ResultStatus::ok;
	}


	ResultStatus OpenDirectory(std::string_view path, DirectoryHandle& handle) override {
		(void)path;
		directoryOpens++;
		openDirectories++;
		if (openDirectories > peakOpenDirectories) {
			peakOpenDirectories = openDirectories;
		}

		cursor = 0;
		handle.index = 0;
		handle.generation = 1;
		return ResultStatus::ok;
	}


	ResultStatus ReadDirectory(DirectoryHandle handle, DirectoryEntry& entry, std::span<char> name) override {
		(void)handle;
		if (cursor >= listing.size()) {
			return ResultStatus::notFound;
		}

		const ScriptedEntry& scripted = listing[cursor];
		cursor++;
		const std::size_t room = name.empty() ? 0 : name.size() - 1;
		const std::size_t copied = scripted.name.size() < room ? scripted.name.size() : room;
		for (std::size_t index = 0; index < copied; index++) {
			name[index] = scripted.name[index];
		}

		if (!name.empty()) {
			name[copied] = '\0';
		}

		entry = scripted.entry;
		entry.nameLength = static_cast<uint32>(scripted.name.size());
		entry.nameTruncated = scripted.name.size() > room;
		return ResultStatus::ok;
	}


	ResultStatus CloseDirectory(DirectoryHandle handle) override {
		(void)handle;
		if (openDirectories > 0) {
			openDirectories--;
		}

		return ResultStatus::ok;
	}


	ResultStatus Rename(std::string_view from, std::string_view to) override {
		(void)from;
		(void)to;
		return ResultStatus::notSupported;
	}


	ResultStatus Remove(std::string_view path) override {
		(void)path;
		return ResultStatus::notSupported;
	}


	ResultStatus MakeDirectory(std::string_view path) override {
		(void)path;
		return ResultStatus::notSupported;
	}


	ResultStatus RemoveDirectory(std::string_view path) override {
		(void)path;
		return ResultStatus::notSupported;
	}
};


// The bytes of the test file of a given size: the byte at each offset is a function of the offset.
inline uint8 FilePatternByte(uint32 index) {
	return static_cast<uint8>((index * 37u + (index >> 8) * 11u + 3u) & 0xFFu);
}


inline std::vector<uint8> FilePattern(uint32 size) {
	std::vector<uint8> bytes(size);
	for (uint32 index = 0; index < size; index++) {
		bytes[index] = FilePatternByte(index);
	}

	return bytes;
}


// A linear congruential step: the random offsets and lengths of the tests come from it, so a failing run repeats.
inline uint32 NextRandom(uint32& state) {
	state = state * 1664525u + 1013904223u;
	return state >> 8;
}


// Appends one listing entry to out, with its fields little-endian: flags(1), size(4), modified time(4), name length(2), name. The name
// is given as it is listed, so a test that expects a cut name passes the cut name.
inline void AppendListingEntry(std::vector<uint8>& out, uint8 flags, uint32 size, uint32 modifiedTime, std::string_view name) {
	out.push_back(flags);
	for (uint32 shift = 0; shift < 32; shift += 8) {
		out.push_back(static_cast<uint8>((size >> shift) & 0xFFu));
	}

	for (uint32 shift = 0; shift < 32; shift += 8) {
		out.push_back(static_cast<uint8>((modifiedTime >> shift) & 0xFFu));
	}

	const uint32 length = static_cast<uint32>(name.size());
	out.push_back(static_cast<uint8>(length & 0xFFu));
	out.push_back(static_cast<uint8>((length >> 8) & 0xFFu));
	for (char letter : name) {
		out.push_back(static_cast<uint8>(letter));
	}
}
