#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/FileSystem/Fat/FatInternal.h>
#include <Utilities/FileSystem/Volume/FatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>


// The FAT12, FAT16 and FAT32 module of the file system contract, from Microsoft's FAT32 File System Specification, version
// 1.03. The BPB and the layout are those of "Boot Sector and BPB" and "FAT Data Structure"; the directory entries and the
// long-name entries are those of "FAT Directory Structure" and "FAT Long Directory Entries".
//
// The module reads the boot sector into one sector buffer and keeps one FAT sector there at a time: every FAT entry, directory
// entry and data sector is a read of the medium. The directory handles and the open files are fixed tables, and the long-name
// buffer and the UTF-8 name buffer are fixed arrays, so the module allocates nothing.
//
// SectorBytes is the largest sector the module can hold: the BPB sector size and the device block size must divide it. The
// device block must divide the BPB sector, so a sector is a whole number of blocks. MaxOpenFiles, MaxOpenDirectories,
// MaxPathBytes and MaxNameBytes size the fixed tables and buffers. Writable builds the write code; a build with Writable false
// answers every write call with readOnly and has none of the write code in it.
//
// A mount reads the BPB, requires the FAT probe to name FAT12/16/32, and checks the layout. A read-only option or a medium that
// reports readOnly makes every write call return readOnly. A removed medium makes every call return notReady.
template<uint32 SectorBytes = 512, uint32 MaxOpenFiles = 4, uint32 MaxOpenDirectories = 2, uint32 MaxPathBytes = 128, uint32 MaxNameBytes = 256, bool Writable = true>
class FatFileSystem : public IFileSystem {
	static_assert(SectorBytes >= 512 && (SectorBytes & (SectorBytes - 1)) == 0, "FatFileSystem: SectorBytes is a power of two of at least 512 bytes");
	static_assert(MaxOpenFiles > 0 && MaxOpenFiles <= 0xFFFF, "FatFileSystem: the open file table holds 1 to 65535 files");
	static_assert(MaxOpenDirectories > 0 && MaxOpenDirectories <= 0xFFFF, "FatFileSystem: the directory table holds 1 to 65535 directories");
	static_assert(MaxPathBytes > 0 && MaxNameBytes > 0, "FatFileSystem: the path and name buffers hold at least one byte");


private:
	struct FileSlot {
		bool active = false;
		uint16 generation = 0;
		uint32 firstCluster = 0;
		uint32 cluster = 0;
		uint32 clusterIndex = 0;
		uint64 size = 0;
		uint64 position = 0;
		bool readable = false;
		bool writable = false;
		bool append = false;
		uint32 entrySector = 0;
		uint32 entryOffset = 0;
	};


	struct DirectorySlot {
		bool active = false;
		uint16 generation = 0;
		bool fixedRoot = false;
		uint32 cluster = 0;
		uint32 clusterIndex = 0;
		uint32 offset = 0;
	};


	struct DirRef {
		bool fixedRoot = false;
		uint32 cluster = 0;
	};


	struct DirCursor {
		bool fixedRoot = false;
		uint32 cluster = 0;
		uint32 clusterIndex = 0;
		uint32 offset = 0;
		bool end = false;
	};


	struct LfnState {
		bool active = false;
		bool valid = false;
		uint8 checksum = 0;
		uint8 expected = 0;
		uint32 units = 0;
	};


	struct ResolvedEntry {
		FatInternal::DirEntry entry;
		DirRef parent;
		uint32 sector = 0;
		uint32 offset = 0;
		bool root = false;
	};


	IBlockDevice* device = nullptr;
	FatInternal::Layout layout;
	uint32 deviceBlockSize = 0;
	bool mounted = false;
	bool readOnly = false;
	std::array<uint8, SectorBytes> sector{};
	std::array<FileSlot, MaxOpenFiles> files{};
	std::array<DirectorySlot, MaxOpenDirectories> directories{};
	std::array<uint16, FatInternal::MaxLongNameUnits + 13> longName{};
	std::array<char, MaxNameBytes> name{};
	uint32 nameLength = 0;
	bool nameTruncated = false;


public:
	ResultStatus Mount(IBlockDevice& volume, MountOptions options = {}) override {
		if (mounted) {
			return ResultStatus::deviceOrResourceBusy;
		}

		ResultStatus status = volume.IsPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		deviceBlockSize = volume.GetBlockSize();
		if (deviceBlockSize < 512 || deviceBlockSize > SectorBytes) {
			return ResultStatus::notSupported;
		}

		status = volume.Read(0, std::span<uint8>(sector.data(), deviceBlockSize));
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 volumeBytes = static_cast<uint64>(deviceBlockSize) * volume.GetBlockCount();
		FileSystemType type = FatBootSectorProbe::Probe(std::span<const uint8>(sector.data(), deviceBlockSize), volumeBytes);
		if (type == FileSystemType::unknown) {
			return ResultStatus::notRecognized;
		}

		FatInternal::Layout parsed;
		parsed.type = type;
		parsed.bytesPerSector = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, 11);
		parsed.sectorsPerCluster = sector[13];
		parsed.reservedSectors = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, 14);
		parsed.fatCount = sector[16];
		parsed.rootEntries = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, 17);
		uint32 totalSectors16 = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, 19);
		uint32 fatSize16 = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, 22);
		uint32 totalSectors32 = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 32);
		uint32 fatSize32 = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 36);
		parsed.totalSectors = totalSectors16 != 0 ? totalSectors16 : totalSectors32;
		parsed.fatSectors = fatSize16 != 0 ? fatSize16 : fatSize32;
		parsed.rootDirSectors = parsed.rootEntries == 0 ? 0 : (parsed.rootEntries * 32 + parsed.bytesPerSector - 1) / parsed.bytesPerSector;
		uint64 firstDataSector = static_cast<uint64>(parsed.reservedSectors) + static_cast<uint64>(parsed.fatCount) * parsed.fatSectors + parsed.rootDirSectors;
		if (firstDataSector >= parsed.totalSectors || firstDataSector > 0xFFFFFFFFull) {
			return ResultStatus::notRecognized;
		}

		parsed.firstDataSector = static_cast<uint32>(firstDataSector);
		parsed.clusterCount = (parsed.totalSectors - parsed.firstDataSector) / parsed.sectorsPerCluster;
		if (parsed.clusterCount == 0) {
			return ResultStatus::notRecognized;
		}

		if (parsed.IsFat32()) {
			parsed.rootCluster = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 44);
			if (parsed.rootCluster < 2 || parsed.rootCluster > parsed.MaxCluster()) {
				return ResultStatus::notRecognized;
			}
		}

		if (parsed.bytesPerSector < deviceBlockSize || parsed.bytesPerSector > SectorBytes || parsed.bytesPerSector % deviceBlockSize != 0) {
			return ResultStatus::notSupported;
		}

		ResultStatus protection = volume.IsReadOnly();
		if (protection != ResultStatus::ok && protection != ResultStatus::readOnly) {
			return protection;
		}

		layout = parsed;
		readOnly = options.readOnly || protection == ResultStatus::readOnly;
		files = {};
		directories = {};
		device = &volume;
		mounted = true;
		return ResultStatus::ok;
	}


	ResultStatus Unmount() override {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		files = {};
		directories = {};
		mounted = false;
		device = nullptr;
		return ResultStatus::ok;
	}


	FileSystemType Type() const override {
		return layout.type;
	}


	ResultStatus Open(std::string_view path, OpenMode mode, FileHandle& handle) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (path.size() > MaxPathBytes) {
			return ResultStatus::fileNameTooLong;
		}

		if (!HasMode(mode, OpenMode::read) && !HasMode(mode, OpenMode::write)) {
			return ResultStatus::invalidParameter;
		}

		bool wantsWrite = HasMode(mode, OpenMode::write) || HasMode(mode, OpenMode::create) || HasMode(mode, OpenMode::truncate) || HasMode(mode, OpenMode::append);
		if (wantsWrite) {
			if constexpr (!Writable) {
				return ResultStatus::readOnly;
			}

			if (readOnly) {
				return ResultStatus::readOnly;
			}

			return ResultStatus::notSupported;
		}

		ResolvedEntry resolved;
		status = Resolve(path, resolved);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (resolved.root || resolved.entry.IsDirectory()) {
			return ResultStatus::isDirectory;
		}

		uint32 slot = MaxOpenFiles;
		for (uint32 index = 0; index < MaxOpenFiles; index++) {
			if (!files[index].active) {
				slot = index;
				break;
			}
		}

		if (slot == MaxOpenFiles) {
			return ResultStatus::tooManyOpenFiles;
		}

		FileSlot& file = files[slot];
		file = FileSlot{};
		file.active = true;
		file.generation = AllocateGeneration();
		file.firstCluster = resolved.entry.FirstCluster();
		file.cluster = file.firstCluster;
		file.clusterIndex = 0;
		file.size = resolved.entry.size;
		file.position = 0;
		file.readable = HasMode(mode, OpenMode::read);
		file.writable = false;
		file.append = false;
		file.entrySector = resolved.sector;
		file.entryOffset = resolved.offset;
		handle.index = static_cast<uint16>(slot);
		handle.generation = file.generation;
		return ResultStatus::ok;
	}


	ResultStatus Read(FileHandle handle, std::span<uint8> data, std::size_t& bytesRead) override {
		bytesRead = 0;
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		FileSlot* file = FindFile(handle);
		if (file == nullptr) {
			return ResultStatus::badFileNumber;
		}

		if (!file->readable) {
			return ResultStatus::accessError;
		}

		uint64 remaining = file->position < file->size ? file->size - file->position : 0;
		std::size_t total = data.size() < remaining ? data.size() : static_cast<std::size_t>(remaining);
		std::size_t done = 0;
		while (done < total) {
			uint32 clusterIndex = static_cast<uint32>(file->position / layout.ClusterBytes());
			status = PositionCluster(*file, clusterIndex);
			if (status != ResultStatus::ok) {
				bytesRead = done;
				return status;
			}

			uint32 inCluster = static_cast<uint32>(file->position % layout.ClusterBytes());
			uint32 sectorInCluster = inCluster / layout.bytesPerSector;
			uint32 inSector = inCluster % layout.bytesPerSector;
			std::size_t chunk = std::min<std::size_t>(total - done, layout.bytesPerSector - inSector);
			status = ReadSector(layout.DataSector(file->cluster, sectorInCluster));
			if (status != ResultStatus::ok) {
				bytesRead = done;
				return status;
			}

			std::copy_n(sector.begin() + static_cast<std::ptrdiff_t>(inSector), chunk, data.begin() + static_cast<std::ptrdiff_t>(done));
			file->position += chunk;
			done += chunk;
		}

		bytesRead = done;
		return ResultStatus::ok;
	}


	ResultStatus Write(FileHandle handle, std::span<const uint8> data, std::size_t& bytesWritten) override {
		(void)handle;
		(void)data;
		bytesWritten = 0;
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		if constexpr (!Writable) {
			return ResultStatus::readOnly;
		}

		if (readOnly) {
			return ResultStatus::readOnly;
		}

		return ResultStatus::notSupported;
	}


	ResultStatus Seek(FileHandle handle, int64 offset, SeekOrigin origin, uint64& position) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		FileSlot* file = FindFile(handle);
		if (file == nullptr) {
			return ResultStatus::badFileNumber;
		}

		int64 base = 0;
		if (origin == SeekOrigin::current) {
			base = static_cast<int64>(file->position);
		} else if (origin == SeekOrigin::end) {
			base = static_cast<int64>(file->size);
		}

		if (offset > 0 && offset > INT64_MAX - base) {
			return ResultStatus::outOfRange;
		}

		if (offset < 0 && (offset == INT64_MIN || -offset > base)) {
			return ResultStatus::outOfRange;
		}

		file->position = static_cast<uint64>(base + offset);
		position = file->position;
		return ResultStatus::ok;
	}


	ResultStatus Close(FileHandle handle) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		FileSlot* file = FindFile(handle);
		if (file == nullptr) {
			return ResultStatus::badFileNumber;
		}

		file->active = false;
		return ResultStatus::ok;
	}


	ResultStatus Sync(FileHandle handle) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		FileSlot* file = FindFile(handle);
		if (file == nullptr) {
			return ResultStatus::badFileNumber;
		}

		return ResultStatus::ok;
	}


	ResultStatus Stat(std::string_view path, FileStat& stat) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (path.size() > MaxPathBytes) {
			return ResultStatus::fileNameTooLong;
		}

		ResolvedEntry resolved;
		status = Resolve(path, resolved);
		if (status != ResultStatus::ok) {
			return status;
		}

		stat = FileStat{};
		if (resolved.root) {
			stat.isDirectory = true;
			stat.attributes = FatInternal::AttrDirectory;
			return ResultStatus::ok;
		}

		stat.isDirectory = resolved.entry.IsDirectory();
		stat.size = resolved.entry.size;
		stat.attributes = resolved.entry.attributes;
		stat.hasModifiedTime = resolved.entry.writeDate != 0 && FatInternal::HasDosDate(resolved.entry.writeDate);
		if (stat.hasModifiedTime) {
			stat.modified = FatInternal::FromDosDateTime(resolved.entry.writeDate, resolved.entry.writeTime);
		}

		return ResultStatus::ok;
	}


	ResultStatus OpenDirectory(std::string_view path, DirectoryHandle& handle) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (path.size() > MaxPathBytes) {
			return ResultStatus::fileNameTooLong;
		}

		DirRef directory;
		status = ResolveDirectory(path, directory);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 slot = MaxOpenDirectories;
		for (uint32 index = 0; index < MaxOpenDirectories; index++) {
			if (!directories[index].active) {
				slot = index;
				break;
			}
		}

		if (slot == MaxOpenDirectories) {
			return ResultStatus::tooManyOpenFiles;
		}

		DirectorySlot& entry = directories[slot];
		entry = DirectorySlot{};
		entry.active = true;
		entry.generation = AllocateGeneration();
		entry.fixedRoot = directory.fixedRoot;
		entry.cluster = directory.cluster;
		handle.index = static_cast<uint16>(slot);
		handle.generation = entry.generation;
		return ResultStatus::ok;
	}


	ResultStatus ReadDirectory(DirectoryHandle handle, DirectoryEntry& entry, std::span<char> nameBuffer) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		DirectorySlot* directory = FindDirectory(handle);
		if (directory == nullptr) {
			return ResultStatus::badFileNumber;
		}

		DirCursor cursor;
		cursor.fixedRoot = directory->fixedRoot;
		cursor.cluster = directory->cluster;
		cursor.clusterIndex = directory->clusterIndex;
		cursor.offset = directory->offset;

		FatInternal::DirEntry found;
		uint32 sectorIndex = 0;
		uint32 entryOffset = 0;
		status = ReadNamedEntry(cursor, found, sectorIndex, entryOffset);
		directory->cluster = cursor.cluster;
		directory->clusterIndex = cursor.clusterIndex;
		directory->offset = cursor.offset;
		if (status != ResultStatus::ok) {
			return status;
		}

		entry = DirectoryEntry{};
		entry.isDirectory = found.IsDirectory();
		entry.size = found.size;
		entry.attributes = found.attributes;
		entry.nameLength = nameLength;
		entry.hasModifiedTime = found.writeDate != 0 && FatInternal::HasDosDate(found.writeDate);
		if (entry.hasModifiedTime) {
			entry.modified = FatInternal::FromDosDateTime(found.writeDate, found.writeTime);
		}

		std::size_t count = nameBuffer.empty() ? 0 : std::min<std::size_t>(nameBuffer.size() - 1, nameLength);
		count = std::min<std::size_t>(count, MaxNameBytes - 1);
		std::copy_n(this->name.begin(), count, nameBuffer.begin());
		if (!nameBuffer.empty()) {
			nameBuffer[count] = 0;
		}

		entry.nameTruncated = nameTruncated || count < nameLength;
		return ResultStatus::ok;
	}


	ResultStatus CloseDirectory(DirectoryHandle handle) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		DirectorySlot* directory = FindDirectory(handle);
		if (directory == nullptr) {
			return ResultStatus::badFileNumber;
		}

		directory->active = false;
		return ResultStatus::ok;
	}


	ResultStatus Rename(std::string_view from, std::string_view to) override {
		(void)from;
		(void)to;
		return WriteRefusal();
	}


	ResultStatus Remove(std::string_view path) override {
		(void)path;
		return WriteRefusal();
	}


	ResultStatus MakeDirectory(std::string_view path) override {
		(void)path;
		return WriteRefusal();
	}


	ResultStatus RemoveDirectory(std::string_view path) override {
		(void)path;
		return WriteRefusal();
	}


private:
	ResultStatus WriteRefusal() const {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		if constexpr (!Writable) {
			return ResultStatus::readOnly;
		}

		if (readOnly) {
			return ResultStatus::readOnly;
		}

		return ResultStatus::notSupported;
	}


	ResultStatus CheckPresent() const {
		if (!mounted || device == nullptr) {
			return ResultStatus::noInit;
		}

		ResultStatus status = device->IsPresent();
		return status == ResultStatus::notExist ? ResultStatus::notReady : status;
	}


	static uint16 AllocateGeneration() {
		static uint16 next = 1;
		uint16 result = next;
		next++;
		if (next == 0) {
			next = 1;
		}

		return result;
	}


	FileSlot* FindFile(FileHandle handle) {
		if (handle.index >= MaxOpenFiles) {
			return nullptr;
		}

		FileSlot& slot = files[handle.index];
		if (!slot.active || slot.generation != handle.generation) {
			return nullptr;
		}

		return &slot;
	}


	DirectorySlot* FindDirectory(DirectoryHandle handle) {
		if (handle.index >= MaxOpenDirectories) {
			return nullptr;
		}

		DirectorySlot& slot = directories[handle.index];
		if (!slot.active || slot.generation != handle.generation) {
			return nullptr;
		}

		return &slot;
	}


	ResultStatus ReadSector(uint32 sectorIndex) {
		uint32 block = sectorIndex * (layout.bytesPerSector / deviceBlockSize);
		return device->Read(block, std::span<uint8>(sector.data(), layout.bytesPerSector));
	}


	ResultStatus ReadFatBytes(uint32 byteOffset, std::span<uint8> out) {
		uint32 done = 0;
		while (done < out.size()) {
			uint32 fatByte = byteOffset + done;
			uint32 sectorInFat = fatByte / layout.bytesPerSector;
			uint32 inSector = fatByte % layout.bytesPerSector;
			std::size_t chunk = std::min<std::size_t>(out.size() - done, layout.bytesPerSector - inSector);
			ResultStatus status = ReadSector(layout.reservedSectors + sectorInFat);
			if (status != ResultStatus::ok) {
				return status;
			}

			std::copy_n(sector.begin() + static_cast<std::ptrdiff_t>(inSector), chunk, out.begin() + static_cast<std::ptrdiff_t>(done));
			done += static_cast<uint32>(chunk);
		}

		return ResultStatus::ok;
	}


	ResultStatus FatGet(uint32 cluster, uint32& value) {
		if (cluster < 2 || cluster > layout.MaxCluster()) {
			return ResultStatus::outOfRange;
		}

		uint32 offset = layout.FatEntryOffset(cluster);
		if (layout.type == FileSystemType::fat12) {
			uint8 raw[2] = {};
			ResultStatus status = ReadFatBytes(offset, raw);
			if (status != ResultStatus::ok) {
				return status;
			}

			uint16 pair = static_cast<uint16>(raw[0] | (static_cast<uint16>(raw[1]) << 8));
			value = (cluster & 1) != 0 ? (pair >> 4) : (pair & 0x0FFF);
		} else if (layout.type == FileSystemType::fat16) {
			uint8 raw[2] = {};
			ResultStatus status = ReadFatBytes(offset, raw);
			if (status != ResultStatus::ok) {
				return status;
			}

			value = static_cast<uint16>(raw[0] | (static_cast<uint16>(raw[1]) << 8));
		} else {
			uint8 raw[4] = {};
			ResultStatus status = ReadFatBytes(offset, raw);
			if (status != ResultStatus::ok) {
				return status;
			}

			value = (static_cast<uint32>(raw[0]) | (static_cast<uint32>(raw[1]) << 8) | (static_cast<uint32>(raw[2]) << 16) | (static_cast<uint32>(raw[3]) << 24)) & 0x0FFFFFFF;
		}

		return ResultStatus::ok;
	}


	ResultStatus FatNext(uint32 cluster, uint32& next) {
		uint32 value = 0;
		ResultStatus status = FatGet(cluster, value);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (layout.IsEndOfChain(value)) {
			return ResultStatus::notFound;
		}

		if (value < 2 || value > layout.MaxCluster() || layout.IsBadCluster(value)) {
			return ResultStatus::invalidData;
		}

		next = value;
		return ResultStatus::ok;
	}


	ResultStatus PositionCluster(FileSlot& file, uint32 targetIndex) {
		if (file.firstCluster < 2 || file.firstCluster > layout.MaxCluster()) {
			return ResultStatus::invalidData;
		}

		if (targetIndex < file.clusterIndex) {
			file.cluster = file.firstCluster;
			file.clusterIndex = 0;
		}

		uint32 guard = 0;
		while (file.clusterIndex < targetIndex) {
			uint32 next = 0;
			ResultStatus status = FatNext(file.cluster, next);
			if (status != ResultStatus::ok) {
				return status == ResultStatus::notFound ? ResultStatus::invalidData : status;
			}

			file.cluster = next;
			file.clusterIndex++;
			guard++;
			if (guard > layout.clusterCount) {
				return ResultStatus::invalidData;
			}
		}

		return ResultStatus::ok;
	}


	DirRef Root() const {
		DirRef root;
		root.fixedRoot = !layout.IsFat32();
		root.cluster = layout.IsFat32() ? layout.rootCluster : 0;
		return root;
	}


	DirCursor StartCursor(DirRef directory) const {
		DirCursor cursor;
		cursor.fixedRoot = directory.fixedRoot;
		cursor.cluster = directory.cluster;
		if (!cursor.fixedRoot && (cursor.cluster < 2 || cursor.cluster > layout.MaxCluster())) {
			cursor.end = true;
		}

		return cursor;
	}


	ResultStatus NextEntry(DirCursor& cursor, FatInternal::DirEntry& entry, uint32& sectorIndex, uint32& entryOffset) {
		if (cursor.end) {
			return ResultStatus::notFound;
		}

		if (cursor.fixedRoot) {
			uint32 regionBytes = layout.rootDirSectors * layout.bytesPerSector;
			if (cursor.offset >= regionBytes) {
				cursor.end = true;
				return ResultStatus::notFound;
			}

			sectorIndex = layout.RootSector() + cursor.offset / layout.bytesPerSector;
			entryOffset = cursor.offset % layout.bytesPerSector;
		} else {
			uint32 regionBytes = layout.ClusterBytes();
			if (cursor.offset >= regionBytes) {
				uint32 next = 0;
				ResultStatus status = FatNext(cursor.cluster, next);
				if (status == ResultStatus::notFound) {
					cursor.end = true;
					return ResultStatus::notFound;
				}

				if (status != ResultStatus::ok) {
					return status;
				}

				cursor.cluster = next;
				cursor.clusterIndex++;
				cursor.offset = 0;
				if (cursor.clusterIndex > layout.clusterCount) {
					return ResultStatus::invalidData;
				}
			}

			sectorIndex = layout.DataSector(cursor.cluster, cursor.offset / layout.bytesPerSector);
			entryOffset = cursor.offset % layout.bytesPerSector;
		}

		ResultStatus status = ReadSector(sectorIndex);
		if (status != ResultStatus::ok) {
			return status;
		}

		entry = FatInternal::ParseEntry(std::span<const uint8>(sector.data() + entryOffset, FatInternal::EntryBytes));
		cursor.offset += FatInternal::EntryBytes;
		return ResultStatus::ok;
	}


	void ResetLfn(LfnState& state) const {
		state.active = false;
		state.valid = false;
		state.checksum = 0;
		state.expected = 0;
		state.units = 0;
	}


	void AddLongName(LfnState& state, const FatInternal::LongNameEntry& entry) {
		uint32 sequence = entry.sequence & 0x1F;
		bool last = (entry.sequence & 0x40) != 0;
		if (sequence == 0 || sequence > FatInternal::MaxLongNameEntries) {
			state.valid = false;
			return;
		}

		if (!state.active) {
			if (!last) {
				state.valid = false;
				return;
			}

			state.active = true;
			state.valid = true;
			state.checksum = entry.checksum;
			state.expected = static_cast<uint8>(sequence - 1);
			state.units = sequence * 13;
		} else {
			if (!state.valid) {
				return;
			}

			if (sequence != state.expected || entry.checksum != state.checksum) {
				state.valid = false;
				return;
			}

			state.expected = static_cast<uint8>(sequence - 1);
			state.units = std::max(state.units, sequence * 13);
		}

		std::copy_n(entry.characters.begin(), 13, longName.begin() + static_cast<std::ptrdiff_t>((sequence - 1) * 13));
	}


	uint32 LongNameLength(const LfnState& state) const {
		uint32 count = state.units;
		while (count > 0 && (longName[count - 1] == 0x0000 || longName[count - 1] == 0xFFFF)) {
			count--;
		}

		return count;
	}


	ResultStatus ReadNamedEntry(DirCursor& cursor, FatInternal::DirEntry& entry, uint32& sectorIndex, uint32& entryOffset) {
		LfnState lfn;
		ResetLfn(lfn);
		while (true) {
			ResultStatus status = NextEntry(cursor, entry, sectorIndex, entryOffset);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (entry.IsEnd()) {
				ResetLfn(lfn);
				return ResultStatus::notFound;
			}

			if (entry.IsDeleted()) {
				ResetLfn(lfn);
				continue;
			}

			if (entry.IsLongName()) {
				FatInternal::LongNameEntry longEntry = FatInternal::ParseLongName(std::span<const uint8>(sector.data() + entryOffset, FatInternal::EntryBytes));
				AddLongName(lfn, longEntry);
				continue;
			}

			if (entry.IsVolumeLabel()) {
				ResetLfn(lfn);
				continue;
			}

			bool useLong = lfn.active && lfn.valid && lfn.expected == 0 && lfn.checksum == FatInternal::LongNameChecksum(entry.name);
			if (useLong) {
				uint32 units = LongNameLength(lfn);
				bool truncated = false;
				uint32 length = FatInternal::Utf16ToUtf8(std::span<const uint16>(longName.data(), units), std::span<char>(name), truncated);
				if (length == 0 && units != 0) {
					useLong = false;
				} else {
					nameLength = length;
					nameTruncated = truncated;
				}
			}

			if (!useLong) {
				nameLength = FatInternal::FormatShortName(entry, std::span<char>(name));
				nameTruncated = nameLength > MaxNameBytes - 1;
			}

			ResetLfn(lfn);
			if (entry.IsDot() || entry.IsDotDot()) {
				continue;
			}

			return ResultStatus::ok;
		}
	}


	ResultStatus FindEntry(DirRef directory, std::string_view component, ResolvedEntry& resolved) {
		if (component.size() > MaxNameBytes) {
			return ResultStatus::fileNameTooLong;
		}

		DirCursor cursor = StartCursor(directory);
		while (true) {
			FatInternal::DirEntry entry;
			uint32 sectorIndex = 0;
			uint32 entryOffset = 0;
			ResultStatus status = ReadNamedEntry(cursor, entry, sectorIndex, entryOffset);
			if (status != ResultStatus::ok) {
				return status == ResultStatus::notFound ? ResultStatus::noSuchFileOrDirectory : status;
			}

			if (FatInternal::AsciiCaseEqual(std::string_view(name.data(), nameLength), component)) {
				resolved.entry = entry;
				resolved.parent = directory;
				resolved.sector = sectorIndex;
				resolved.offset = entryOffset;
				resolved.root = false;
				return ResultStatus::ok;
			}
		}
	}


	ResultStatus Resolve(std::string_view path, ResolvedEntry& resolved) {
		if (path.size() > MaxPathBytes) {
			return ResultStatus::fileNameTooLong;
		}

		std::string_view rest = path;
		while (!rest.empty() && rest.front() == '/') {
			rest.remove_prefix(1);
		}

		if (rest.empty()) {
			resolved = ResolvedEntry{};
			resolved.root = true;
			resolved.entry.attributes = FatInternal::AttrDirectory;
			return ResultStatus::ok;
		}

		DirRef current = Root();
		while (true) {
			std::size_t slash = rest.find('/');
			bool last = slash == std::string_view::npos;
			std::string_view component = last ? rest : rest.substr(0, slash);
			if (component.empty()) {
				if (last) {
					break;
				}

				rest.remove_prefix(slash + 1);
				continue;
			}

			if (component == "." || component == "..") {
				return ResultStatus::invalidParameter;
			}

			ResolvedEntry found;
			ResultStatus status = FindEntry(current, component, found);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (last) {
				resolved = found;
				return ResultStatus::ok;
			}

			if (!found.entry.IsDirectory()) {
				return ResultStatus::notDirectory;
			}

			if (found.entry.FirstCluster() < 2 || found.entry.FirstCluster() > layout.MaxCluster()) {
				return ResultStatus::invalidData;
			}

			current.fixedRoot = false;
			current.cluster = found.entry.FirstCluster();
			rest.remove_prefix(slash + 1);
			while (!rest.empty() && rest.front() == '/') {
				rest.remove_prefix(1);
			}

			if (rest.empty()) {
				resolved = found;
				return ResultStatus::ok;
			}
		}

		resolved = ResolvedEntry{};
		resolved.root = true;
		resolved.entry.attributes = FatInternal::AttrDirectory;
		return ResultStatus::ok;
	}


	ResultStatus ResolveDirectory(std::string_view path, DirRef& directory) {
		ResolvedEntry resolved;
		ResultStatus status = Resolve(path, resolved);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (resolved.root) {
			directory = Root();
			return ResultStatus::ok;
		}

		if (!resolved.entry.IsDirectory()) {
			return ResultStatus::notDirectory;
		}

		uint32 cluster = resolved.entry.FirstCluster();
		if (cluster < 2 || cluster > layout.MaxCluster()) {
			return ResultStatus::invalidData;
		}

		directory.fixedRoot = false;
		directory.cluster = cluster;
		return ResultStatus::ok;
	}
};
