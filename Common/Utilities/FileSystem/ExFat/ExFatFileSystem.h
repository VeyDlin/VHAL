#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/FileSystem/ExFat/ExFatInternal.h>
#include <Utilities/FileSystem/Fat/FatInternal.h>
#include <Utilities/FileSystem/Volume/ExFatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>


// The read-only exFAT module of the file system contract, from Microsoft's exFAT file system specification, revision 1.00. The
// boot sector is section 3.1, the FAT is section 4.1, the cluster heap is section 5.1, the directory entries are sections 6 and 7,
// and the implementation rules are section 8.
//
// The module reads the main boot sector and its checksum, the root directory, and the allocation bitmap, up-case table and volume
// label that the root directory describes. Every write call returns readOnly, and the module has no write code in it. A file's
// clusters come from the FAT chain, or from a contiguous run when the stream extension says NoFatChain. A byte past the valid
// data length reads as zero.
//
// The up-case table is not held in RAM: a name's characters are up-cased by a read of the table's sector, so the table costs
// no buffer. The table is verified once, at mount, against its checksum and its mandatory first 128 mappings. A table shorter than
// 65536 units maps the units past its end to themselves.
//
// SectorBytes is the largest sector the module can hold: the sector size of the volume and the device block size must divide it
// and be a power of two. MaxOpenFiles, MaxOpenDirectories, MaxPathBytes and MaxNameBytes size the fixed tables and buffers.
// MaxPathBytes limits a path in UTF-8 bytes; MaxNameBytes limits the UTF-8 name a listing copies, not the names that match, which
// are compared in UTF-16 whole.
//
// The module does not read the backup boot region, the second FAT or the extended and OEM sectors of the boot region, and it
// refuses a volume with two FATs (TexFAT, section 1.5) with notSupported.
template<uint32 SectorBytes = 512, uint32 MaxOpenFiles = 4, uint32 MaxOpenDirectories = 2, uint32 MaxPathBytes = 128, uint32 MaxNameBytes = 256>
class ExFatFileSystem : public IFileSystem {
	static_assert(SectorBytes >= 512 && (SectorBytes & (SectorBytes - 1)) == 0, "ExFatFileSystem: SectorBytes is a power of two of at least 512 bytes");
	static_assert(SectorBytes <= 4096, "ExFatFileSystem: SectorBytes is at most 4096 bytes, the largest sector of exFAT (section 9.1)");
	static_assert(MaxOpenFiles > 0 && MaxOpenFiles <= 0xFFFF, "ExFatFileSystem: the open file table holds 1 to 65535 files");
	static_assert(MaxOpenDirectories > 0 && MaxOpenDirectories <= 0xFFFF, "ExFatFileSystem: the directory table holds 1 to 65535 directories");
	static_assert(MaxPathBytes > 0 && MaxNameBytes > 0, "ExFatFileSystem: the path and name buffers hold at least one byte");


private:
	enum class SetKind : uint8 {
		file,
		bitmap,
		upCaseTable,
		volumeLabel,
	};


	struct FileSlot {
		bool active = false;
		uint16 generation = 0;
		uint32 firstCluster = 0;
		uint32 cluster = 0;
		uint32 clusterIndex = 0;
		bool noFatChain = false;
		uint64 dataLength = 0;
		uint64 validDataLength = 0;
		uint64 position = 0;
	};


	struct DirectoryCursor {
		uint32 firstCluster = 0;
		uint32 cluster = 0;
		uint32 clusterIndex = 0;
		uint32 offset = 0;
		uint64 dataLength = 0;
		bool noFatChain = false;
		bool root = false;
		bool end = false;
	};


	struct DirectorySlot {
		bool active = false;
		uint16 generation = 0;
		DirectoryCursor cursor;
	};


	struct DirRef {
		uint32 firstCluster = 0;
		uint64 dataLength = 0;
		bool noFatChain = false;
		bool root = false;
	};


	// One entry set of a directory: a file, or one of the three root entries that describe the volume's structures.
	struct EntrySet {
		SetKind kind = SetKind::file;
		uint16 attributes = 0;
		uint32 timestamp = 0;
		uint32 firstCluster = 0;
		bool noFatChain = false;
		uint64 dataLength = 0;
		uint64 validDataLength = 0;
		uint32 nameUnitCount = 0;
		uint16 nameHash = 0;
		uint32 tableChecksum = 0;
	};


	struct ResolvedEntry {
		EntrySet set;
		bool root = false;
	};


	IBlockDevice* device = nullptr;
	bool mounted = false;
	uint32 deviceBlockShift = 0;
	uint32 deviceBlockBytes = 0;
	uint32 sectorBytes = 0;
	uint32 sectorShift = 0;
	uint32 blockShift = 0;
	uint32 clusterShift = 0;
	uint32 sectorsPerClusterShift = 0;
	uint64 volumeLength = 0;
	uint32 fatOffset = 0;
	uint32 clusterHeapOffset = 0;
	uint32 clusterCount = 0;
	uint32 rootFirstCluster = 0;
	uint32 upCaseFirstCluster = 0;
	uint64 upCaseDataLength = 0;
	uint32 upCaseCachedIndex = 0;
	uint32 upCaseCachedCluster = 0;
	uint32 labelUnitCount = 0;
	std::array<uint8, SectorBytes> sector{};
	std::array<FileSlot, MaxOpenFiles> files{};
	std::array<DirectorySlot, MaxOpenDirectories> directories{};
	std::array<uint16, ExFatInternal::MaxNameUnits> setUnits{};
	std::array<uint16, ExFatInternal::MaxNameUnits> queryUnits{};
	std::array<uint16, ExFatInternal::MaxLabelUnits> labelUnits{};
	std::array<char, MaxNameBytes> name{};


public:
	ResultStatus Mount(IBlockDevice& volume, MountOptions = {}) override {
		if (mounted) {
			return ResultStatus::deviceOrResourceBusy;
		}

		ResultStatus status = volume.IsPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 blockBytes = volume.GetBlockSize();
		if (blockBytes < 512 || blockBytes > SectorBytes || (blockBytes & (blockBytes - 1)) != 0) {
			return ResultStatus::notSupported;
		}

		status = volume.Read(0, std::span<uint8>(sector.data(), blockBytes));
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 volumeBytes = static_cast<uint64>(blockBytes) * volume.GetBlockCount();
		if (ExFatBootSectorProbe::Probe(std::span<const uint8>(sector.data(), blockBytes), volumeBytes) != FileSystemType::exFat) {
			return ResultStatus::notRecognized;
		}

		device = &volume;
		status = MountVolume(blockBytes, volumeBytes);
		if (status != ResultStatus::ok) {
			device = nullptr;
			return status;
		}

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
		return FileSystemType::exFat;
	}


	// The mount is read-only, so every mode that writes is readOnly, and a mode with no read flag is invalidParameter.
	ResultStatus Open(std::string_view path, OpenMode mode, FileHandle& handle) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (path.size() > MaxPathBytes) {
			return ResultStatus::fileNameTooLong;
		}

		if (HasMode(mode, OpenMode::write) || HasMode(mode, OpenMode::create) || HasMode(mode, OpenMode::truncate) || HasMode(mode, OpenMode::append)) {
			return ResultStatus::readOnly;
		}

		if (!HasMode(mode, OpenMode::read)) {
			return ResultStatus::invalidParameter;
		}

		ResolvedEntry resolved;
		status = Resolve(path, resolved);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (resolved.root || IsDirectory(resolved.set.attributes)) {
			return ResultStatus::isDirectory;
		}

		uint32 slot = FindFreeFileSlot();
		if (slot == MaxOpenFiles) {
			return ResultStatus::tooManyOpenFiles;
		}

		FileSlot& file = files[slot];
		file = FileSlot{};
		file.active = true;
		file.generation = AllocateGeneration();
		file.firstCluster = resolved.set.firstCluster;
		file.cluster = file.firstCluster;
		file.clusterIndex = 0;
		file.noFatChain = resolved.set.noFatChain;
		file.dataLength = resolved.set.dataLength;
		file.validDataLength = resolved.set.validDataLength;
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

		uint64 remaining = file->position < file->dataLength ? file->dataLength - file->position : 0;
		std::size_t total = static_cast<std::size_t>(std::min<uint64>(data.size(), remaining));
		std::size_t done = 0;
		while (done < total) {
			std::size_t wanted = total - done;
			if (file->position >= file->validDataLength) {
				std::size_t zeros = static_cast<std::size_t>(std::min<uint64>(wanted, file->dataLength - file->position));
				std::span<uint8> part = data.subspan(done, zeros);
				std::fill(part.begin(), part.end(), static_cast<uint8>(0));
				done += zeros;
				file->position += zeros;
				continue;
			}

			std::size_t count = 0;
			status = ReadFileBytes(*file, data.subspan(done, wanted), count);
			if (status != ResultStatus::ok) {
				bytesRead = done;
				return status;
			}

			done += count;
			file->position += count;
		}

		bytesRead = done;
		return ResultStatus::ok;
	}


	ResultStatus Write(FileHandle, std::span<const uint8>, std::size_t& bytesWritten) override {
		bytesWritten = 0;
		return ResultStatus::readOnly;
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
			base = static_cast<int64>(file->dataLength);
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

		if (FindFile(handle) == nullptr) {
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
			stat.attributes = ExFatInternal::AttrDirectory;
			return ResultStatus::ok;
		}

		stat.isDirectory = IsDirectory(resolved.set.attributes);
		stat.size = resolved.set.dataLength;
		stat.attributes = resolved.set.attributes;
		stat.hasModifiedTime = ExFatInternal::FromTimestamp(resolved.set.timestamp, stat.modified);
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

		ResolvedEntry resolved;
		status = Resolve(path, resolved);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!resolved.root && !IsDirectory(resolved.set.attributes)) {
			return ResultStatus::notDirectory;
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
		entry.cursor = StartCursor(ReferenceOf(resolved));
		handle.index = static_cast<uint16>(slot);
		handle.generation = entry.generation;
		return ResultStatus::ok;
	}


	// Copies the next file's name into nameBuffer and reports the entry. The name is converted from UTF-16 to UTF-8 and cut to
	// nameBuffer.size() - 1 bytes; nameTruncated says that the whole name did not fit. A set whose name is not valid UTF-16 is skipped.
	ResultStatus ReadDirectory(DirectoryHandle handle, DirectoryEntry& entry, std::span<char> nameBuffer) override {
		ResultStatus status = CheckPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		DirectorySlot* directory = FindDirectory(handle);
		if (directory == nullptr) {
			return ResultStatus::badFileNumber;
		}

		while (true) {
			EntrySet set;
			status = NextSet(directory->cursor, set);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (set.kind != SetKind::file) {
				continue;
			}

			bool truncated = false;
			uint32 length = FatInternal::Utf16ToUtf8(std::span<const uint16>(setUnits.data(), set.nameUnitCount), std::span<char>(name), truncated);
			if (length == 0) {
				continue;
			}

			entry = DirectoryEntry{};
			entry.isDirectory = IsDirectory(set.attributes);
			entry.size = set.dataLength;
			entry.attributes = set.attributes;
			entry.nameLength = length;
			entry.hasModifiedTime = ExFatInternal::FromTimestamp(set.timestamp, entry.modified);

			std::size_t stored = std::string_view(name.data()).size();
			std::size_t count = nameBuffer.empty() ? 0 : std::min<std::size_t>(nameBuffer.size() - 1, stored);
			std::copy_n(name.begin(), count, nameBuffer.begin());
			if (!nameBuffer.empty()) {
				nameBuffer[count] = 0;
			}

			entry.nameTruncated = truncated || count < length;
			return ResultStatus::ok;
		}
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


	ResultStatus Rename(std::string_view, std::string_view) override {
		return ResultStatus::readOnly;
	}


	ResultStatus Remove(std::string_view) override {
		return ResultStatus::readOnly;
	}


	ResultStatus MakeDirectory(std::string_view) override {
		return ResultStatus::readOnly;
	}


	ResultStatus RemoveDirectory(std::string_view) override {
		return ResultStatus::readOnly;
	}


private:
	static bool IsDirectory(uint16 attributes) {
		return (attributes & ExFatInternal::AttrDirectory) != 0;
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


	ResultStatus CheckPresent() const {
		if (!mounted || device == nullptr) {
			return ResultStatus::noInit;
		}

		ResultStatus status = device->IsPresent();
		return status == ResultStatus::notExist ? ResultStatus::notReady : status;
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


	uint32 FindFreeFileSlot() const {
		for (uint32 index = 0; index < MaxOpenFiles; index++) {
			if (!files[index].active) {
				return index;
			}
		}

		return MaxOpenFiles;
	}


	uint32 ClusterBytes() const {
		return 1U << clusterShift;
	}


	uint64 AllocationClusters(uint64 dataLength) const {
		return (dataLength + ClusterBytes() - 1) >> clusterShift;
	}


	// The first sector of a cluster's data, plus an offset inside the cluster. The clusters are bounded by the callers, so the sum
	// is inside the volume, which the mount checked against VolumeLength.
	uint64 DataSectorIndex(uint32 cluster, uint32 sectorInCluster) const {
		return static_cast<uint64>(clusterHeapOffset) + (static_cast<uint64>(cluster - ExFatInternal::FirstCluster) << sectorsPerClusterShift) + sectorInCluster;
	}


	DirRef RootReference() const {
		DirRef root;
		root.firstCluster = rootFirstCluster;
		root.root = true;
		return root;
	}


	DirRef ReferenceOf(const ResolvedEntry& resolved) const {
		if (resolved.root) {
			return RootReference();
		}

		DirRef reference;
		reference.firstCluster = resolved.set.firstCluster;
		reference.dataLength = resolved.set.dataLength;
		reference.noFatChain = resolved.set.noFatChain;
		return reference;
	}


	DirectoryCursor StartCursor(const DirRef& directory) const {
		DirectoryCursor cursor;
		cursor.firstCluster = directory.firstCluster;
		cursor.cluster = directory.firstCluster;
		cursor.dataLength = directory.dataLength;
		cursor.noFatChain = directory.noFatChain;
		cursor.root = directory.root;
		return cursor;
	}


	// A sector of the volume, read into the sector buffer. The sector number is bounded by VolumeLength and the block by the device.
	ResultStatus ReadSector(uint64 sectorIndex) {
		if (sectorIndex >= volumeLength) {
			return ResultStatus::invalidData;
		}

		uint64 block = sectorIndex << blockShift;
		if (block >= device->GetBlockCount()) {
			return ResultStatus::outOfRange;
		}

		return device->Read(static_cast<uint32>(block), std::span<uint8>(sector.data(), sectorBytes));
	}


	// The FAT entry of a cluster, read as the device block that holds it. A cluster outside the cluster heap is invalidData, and an
	// entry that is neither the end of the chain nor another cluster of the heap is invalidData too.
	ResultStatus FatNext(uint32 cluster, uint32& next) {
		if (cluster < ExFatInternal::FirstCluster || cluster > clusterCount + 1) {
			return ResultStatus::invalidData;
		}

		uint64 byteOffset = (static_cast<uint64>(fatOffset) << sectorShift) + static_cast<uint64>(cluster) * 4;
		uint64 block = byteOffset >> deviceBlockShift;
		if (block >= device->GetBlockCount()) {
			return ResultStatus::outOfRange;
		}

		ResultStatus status = device->Read(static_cast<uint32>(block), std::span<uint8>(sector.data(), deviceBlockBytes));
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 inBlock = static_cast<uint32>(byteOffset & (deviceBlockBytes - 1));
		uint32 value = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, inBlock);
		if (value == ExFatInternal::EndOfChain) {
			return ResultStatus::notFound;
		}

		if (value < ExFatInternal::FirstCluster || value > clusterCount + 1) {
			return ResultStatus::invalidData;
		}

		next = value;
		return ResultStatus::ok;
	}


		// The FAT chain of a file holds exactly the clusters its data length needs, and the last of them is followed by the end of the
	// chain (section 4.1). A loop, a bad cluster, or a chain that ends early or runs on is invalidData.
	ResultStatus ChainMatchesLength(uint32 firstCluster, uint64 dataLength) {
		uint64 needed = AllocationClusters(dataLength);
		uint32 cluster = firstCluster;
		for (uint64 index = 1; index < needed; index++) {
			uint32 next = 0;
			ResultStatus status = FatNext(cluster, next);
			if (status == ResultStatus::notFound) {
				return ResultStatus::invalidData;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			cluster = next;
		}

		uint32 next = 0;
		ResultStatus status = FatNext(cluster, next);
		if (status == ResultStatus::notFound) {
			return ResultStatus::ok;
		}

		if (status == ResultStatus::ok) {
			return ResultStatus::invalidData;
		}

		return status;
	}


	// The root directory's chain must end (section 4.1). The walk is bounded by the cluster count, so a loop is invalidData.
	ResultStatus CheckRootChain() {
		uint32 cluster = rootFirstCluster;
		for (uint64 guard = 0; guard <= clusterCount; guard++) {
			uint32 next = 0;
			ResultStatus status = FatNext(cluster, next);
			if (status == ResultStatus::notFound) {
				return ResultStatus::ok;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			cluster = next;
		}

		return ResultStatus::invalidData;
	}


	// The cluster at an index of a file's data. A contiguous file is the first cluster plus the index. A chain is walked from the
	// last cluster this file read, and the walk is bounded by the cluster count, so a loop is invalidData.
	ResultStatus FileCluster(FileSlot& file, uint32 index, uint32& cluster) {
		if (file.noFatChain) {
			if (index >= AllocationClusters(file.dataLength)) {
				return ResultStatus::invalidData;
			}

			uint64 value = static_cast<uint64>(file.firstCluster) + index;
			if (value > static_cast<uint64>(clusterCount) + 1) {
				return ResultStatus::invalidData;
			}

			cluster = static_cast<uint32>(value);
			return ResultStatus::ok;
		}

		if (index < file.clusterIndex) {
			file.cluster = file.firstCluster;
			file.clusterIndex = 0;
		}

		uint32 guard = 0;
		while (file.clusterIndex < index) {
			uint32 next = 0;
			ResultStatus status = FatNext(file.cluster, next);
			if (status == ResultStatus::notFound) {
				return ResultStatus::invalidData;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			file.cluster = next;
			file.clusterIndex++;
			guard++;
			if (guard > clusterCount) {
				return ResultStatus::invalidData;
			}
		}

		cluster = file.cluster;
		return ResultStatus::ok;
	}


	// Reads the bytes of a file that lie before its valid data length, at the position. The count is at most the bytes that the
	// caller wants, and it stops at the valid data length; a contiguous file reads its whole sectors in one device call.
	ResultStatus ReadFileBytes(FileSlot& file, std::span<uint8> out, std::size_t& count) {
		count = 0;
		uint64 position = file.position;
		uint64 limit = std::min<uint64>(out.size(), file.validDataLength - position);
		uint32 clusterIndex = static_cast<uint32>(position >> clusterShift);
		uint32 inCluster = static_cast<uint32>(position & (ClusterBytes() - 1));
		uint32 cluster = 0;
		ResultStatus status = FileCluster(file, clusterIndex, cluster);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 sectorInCluster = inCluster >> sectorShift;
		uint32 inSector = inCluster & (sectorBytes - 1);
		if (file.noFatChain && inSector == 0) {
			uint64 allocationEnd = AllocationClusters(file.dataLength) << clusterShift;
			uint64 run = std::min<uint64>(limit, allocationEnd - position);
			run &= ~static_cast<uint64>(sectorBytes - 1);
			if (run >= sectorBytes) {
				uint64 block = DataSectorIndex(cluster, sectorInCluster) << blockShift;
				if (block >= device->GetBlockCount()) {
					return ResultStatus::outOfRange;
				}

				status = device->Read(static_cast<uint32>(block), out.first(static_cast<std::size_t>(run)));
				if (status != ResultStatus::ok) {
					return status;
				}

				count = static_cast<std::size_t>(run);
				return ResultStatus::ok;
			}
		}

		status = ReadSector(DataSectorIndex(cluster, sectorInCluster));
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 chunk = std::min<uint64>(limit, sectorBytes - inSector);
		std::copy_n(sector.begin() + static_cast<std::ptrdiff_t>(inSector), static_cast<std::size_t>(chunk), out.begin());
		count = static_cast<std::size_t>(chunk);
		return ResultStatus::ok;
	}


	// The 32-byte entry at the cursor. The cursor moves past it. The end of the directory is notFound; a chain that ends inside
	// the directory is the end too, and a chain longer than the cluster count is invalidData.
	ResultStatus NextEntry(DirectoryCursor& cursor, std::array<uint8, ExFatInternal::EntryBytes>& entry) {
		if (cursor.end) {
			return ResultStatus::notFound;
		}

		if (cursor.offset >= ClusterBytes()) {
			if (cursor.noFatChain) {
				if (cursor.clusterIndex + 1 >= AllocationClusters(cursor.dataLength)) {
					cursor.end = true;
					return ResultStatus::notFound;
				}

				if (cursor.cluster + 1 > clusterCount + 1) {
					return ResultStatus::invalidData;
				}

				cursor.cluster++;
			} else {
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
			}

			cursor.clusterIndex++;
			cursor.offset = 0;
			if (cursor.clusterIndex > clusterCount) {
				return ResultStatus::invalidData;
			}
		}

		uint32 sectorInCluster = cursor.offset >> sectorShift;
		ResultStatus status = ReadSector(DataSectorIndex(cursor.cluster, sectorInCluster));
		if (status != ResultStatus::ok) {
			return status;
		}

		std::copy_n(sector.begin() + static_cast<std::ptrdiff_t>(cursor.offset & (sectorBytes - 1)), ExFatInternal::EntryBytes, entry.begin());
		cursor.offset += ExFatInternal::EntryBytes;
		return ResultStatus::ok;
	}


	// The next entry set of a directory that this module reads: a valid file set, or one of the root's volume structures. A set that
	// fails its checksum or its structure is skipped; an unrecognized benign set is skipped; an unrecognized critical entry, or a
	// root structure in another directory, is invalidData (section 6.3.1.2.1, 6.4.1.2.1 and 8.2). notFound is the end.
	ResultStatus NextSet(DirectoryCursor& cursor, EntrySet& set) {
		while (true) {
			std::array<uint8, ExFatInternal::EntryBytes> entry{};
			ResultStatus status = NextEntry(cursor, entry);
			if (status != ResultStatus::ok) {
				return status;
			}

			uint8 type = entry[0];
			if (type == 0) {
				cursor.end = true;
				return ResultStatus::notFound;
			}

			if ((type & ExFatInternal::EntryInUse) == 0) {
				continue;
			}

			if ((type & ExFatInternal::EntryCategory) != 0) {
				continue;
			}

			if (type == ExFatInternal::EntryTypeFile) {
				bool valid = false;
				status = ReadFileSet(cursor, entry, set, valid);
				if (status != ResultStatus::ok) {
					return status;
				}

				if (valid) {
					return ResultStatus::ok;
				}

				continue;
			}

			if (type == ExFatInternal::EntryTypeBitmap || type == ExFatInternal::EntryTypeUpCase || type == ExFatInternal::EntryTypeVolumeLabel) {
				if (!cursor.root) {
					return ResultStatus::invalidData;
				}

				return ReadRootEntry(entry, set);
			}

			bool benign = (type & ExFatInternal::EntryImportance) != 0;
			if (!benign) {
				return ResultStatus::invalidData;
			}

			for (uint32 index = 0; index < entry[1]; index++) {
				std::array<uint8, ExFatInternal::EntryBytes> skipped{};
				status = NextEntry(cursor, skipped);
				if (status != ResultStatus::ok) {
					return status;
				}
			}
		}
	}


	// A root entry of the volume structures: the allocation bitmap, the up-case table or the volume label. Each is one entry.
	ResultStatus ReadRootEntry(const std::array<uint8, ExFatInternal::EntryBytes>& entry, EntrySet& set) {
		set = EntrySet{};
		if (entry[0] == ExFatInternal::EntryTypeBitmap) {
			set.kind = SetKind::bitmap;
			set.firstCluster = ByteOrderCodec::Get<uint32, ByteOrder::little>(entry, 20);
			set.dataLength = ByteOrderCodec::Get<uint64, ByteOrder::little>(entry, 24);
			return ResultStatus::ok;
		}

		if (entry[0] == ExFatInternal::EntryTypeUpCase) {
			set.kind = SetKind::upCaseTable;
			set.tableChecksum = ByteOrderCodec::Get<uint32, ByteOrder::little>(entry, 4);
			set.firstCluster = ByteOrderCodec::Get<uint32, ByteOrder::little>(entry, 20);
			set.dataLength = ByteOrderCodec::Get<uint64, ByteOrder::little>(entry, 24);
			return ResultStatus::ok;
		}

		uint32 count = entry[1];
		if (count > ExFatInternal::MaxLabelUnits) {
			return ResultStatus::invalidData;
		}

		set.kind = SetKind::volumeLabel;
		set.nameUnitCount = count;
		for (uint32 index = 0; index < count; index++) {
			setUnits[index] = ByteOrderCodec::Get<uint16, ByteOrder::little>(entry, 2 + index * 2);
		}

		return ResultStatus::ok;
	}


	// The file set that starts with the primary entry. Its secondary entries are read in full, so the checksum covers the whole set
	// before a field is used. The set is valid when the checksum matches, the stream extension and the name entries are in order,
	// and the lengths agree with the cluster heap; otherwise valid stays false and the caller skips the set.
	ResultStatus ReadFileSet(DirectoryCursor& cursor, const std::array<uint8, ExFatInternal::EntryBytes>& primary, EntrySet& set, bool& valid) {
		valid = false;
		uint32 secondaryCount = primary[1];
		uint16 storedChecksum = ByteOrderCodec::Get<uint16, ByteOrder::little>(primary, 2);
		uint16 checksum = ExFatInternal::EntrySetChecksumStep(0, primary, true);
		std::array<uint8, ExFatInternal::EntryBytes> stream{};
		bool streamSeen = false;
		bool extrasSeen = false;
		bool structureOk = true;
		uint32 nameEntries = 0;
		for (uint32 index = 1; index <= secondaryCount; index++) {
			std::array<uint8, ExFatInternal::EntryBytes> entry{};
			ResultStatus status = NextEntry(cursor, entry);
			if (status == ResultStatus::notFound) {
				return ResultStatus::ok;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			checksum = ExFatInternal::EntrySetChecksumStep(checksum, entry, false);
			uint8 type = entry[0];
			if (index == 1) {
				if (type == ExFatInternal::EntryTypeStream) {
					streamSeen = true;
					stream = entry;
				} else {
					structureOk = false;
				}
			} else if (type == ExFatInternal::EntryTypeName && streamSeen && !extrasSeen) {
				nameEntries++;
				if (nameEntries > ExFatInternal::MaxNameEntries) {
					structureOk = false;
				} else {
					for (uint32 unit = 0; unit < ExFatInternal::NameUnitsPerEntry; unit++) {
						setUnits[(nameEntries - 1) * ExFatInternal::NameUnitsPerEntry + unit] = ByteOrderCodec::Get<uint16, ByteOrder::little>(entry, 2 + unit * 2);
					}
				}
			} else if ((type & (ExFatInternal::EntryInUse | ExFatInternal::EntryCategory | ExFatInternal::EntryImportance)) == (ExFatInternal::EntryInUse | ExFatInternal::EntryCategory | ExFatInternal::EntryImportance)) {
				extrasSeen = true;
			} else {
				structureOk = false;
			}
		}

		if (!streamSeen || !structureOk || secondaryCount < 2 || nameEntries == 0 || checksum != storedChecksum) {
			return ResultStatus::ok;
		}

		uint8 flags = stream[1];
		uint32 nameLength = stream[3];
		bool noFatChain = (flags & ExFatInternal::StreamNoFatChain) != 0;
		if ((flags & ExFatInternal::StreamAllocationPossible) == 0 || nameLength < 1 || nameLength > ExFatInternal::MaxNameUnits) {
			return ResultStatus::ok;
		}

		if (nameEntries != (nameLength + ExFatInternal::NameUnitsPerEntry - 1) / ExFatInternal::NameUnitsPerEntry) {
			return ResultStatus::ok;
		}

		uint16 attributes = ByteOrderCodec::Get<uint16, ByteOrder::little>(primary, 4);
		bool directory = IsDirectory(attributes);
		uint32 firstCluster = ByteOrderCodec::Get<uint32, ByteOrder::little>(stream, 20);
		uint64 dataLength = ByteOrderCodec::Get<uint64, ByteOrder::little>(stream, 24);
		uint64 validDataLength = ByteOrderCodec::Get<uint64, ByteOrder::little>(stream, 8);
		if (validDataLength > dataLength) {
			return ResultStatus::ok;
		}

		if (firstCluster == 0) {
			if (dataLength != 0 || noFatChain || directory) {
				return ResultStatus::ok;
			}
		} else if (firstCluster < ExFatInternal::FirstCluster || firstCluster > clusterCount + 1) {
			return ResultStatus::ok;
		} else if (noFatChain && dataLength == 0) {
			return ResultStatus::ok;
		}

		if (dataLength > (static_cast<uint64>(clusterCount) << clusterShift)) {
			return ResultStatus::ok;
		}

		if (directory && (validDataLength != dataLength || dataLength > ExFatInternal::MaxDirectoryBytes)) {
			return ResultStatus::ok;
		}

		set = EntrySet{};
		if (firstCluster != 0 && !noFatChain) {
			ResultStatus chain = ChainMatchesLength(firstCluster, dataLength);
			if (chain == ResultStatus::invalidData) {
				return ResultStatus::ok;
			}

			if (chain != ResultStatus::ok) {
				return chain;
			}
		}

		set.kind = SetKind::file;
		set.attributes = attributes;
		set.timestamp = ByteOrderCodec::Get<uint32, ByteOrder::little>(primary, 12);
		set.firstCluster = firstCluster;
		set.noFatChain = noFatChain;
		set.dataLength = dataLength;
		set.validDataLength = validDataLength;
		set.nameUnitCount = nameLength;
		set.nameHash = ByteOrderCodec::Get<uint16, ByteOrder::little>(stream, 4);
		valid = true;
		return ResultStatus::ok;
	}


	// The up-cased UTF-16 unit of a unit, read from the table's sector. A unit past the table is itself.
	ResultStatus UpCaseUnit(uint16 unit, uint16& result) {
		result = unit;
		if (static_cast<uint64>(unit) >= upCaseDataLength / 2) {
			return ResultStatus::ok;
		}

		uint32 byteOffset = static_cast<uint32>(unit) * 2;
		uint32 clusterIndex = byteOffset >> clusterShift;
		if (clusterIndex < upCaseCachedIndex) {
			upCaseCachedIndex = 0;
			upCaseCachedCluster = upCaseFirstCluster;
		}

		uint32 guard = 0;
		while (upCaseCachedIndex < clusterIndex) {
			uint32 next = 0;
			ResultStatus status = FatNext(upCaseCachedCluster, next);
			if (status == ResultStatus::notFound) {
				return ResultStatus::invalidData;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			upCaseCachedCluster = next;
			upCaseCachedIndex++;
			guard++;
			if (guard > clusterCount) {
				return ResultStatus::invalidData;
			}
		}

		uint32 inCluster = byteOffset & (ClusterBytes() - 1);
		ResultStatus status = ReadSector(DataSectorIndex(upCaseCachedCluster, inCluster >> sectorShift));
		if (status != ResultStatus::ok) {
			return status;
		}

		result = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, inCluster & (sectorBytes - 1));
		return ResultStatus::ok;
	}


	// Whether an entry set's name is the name of the query, under the up-case table. The name hash of the set is checked first,
	// as section 7.6.4 allows, and the names are compared unit by unit only when the hashes agree.
	ResultStatus FindEntry(const DirRef& directory, std::string_view component, ResolvedEntry& resolved, bool& found) {
		found = false;
		uint32 count = 0;
		ResultStatus status = ExFatInternal::Utf8ToUnits(component, queryUnits, count);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (uint32 index = 0; index < count; index++) {
			uint16 upCased = 0;
			status = UpCaseUnit(queryUnits[index], upCased);
			if (status != ResultStatus::ok) {
				return status;
			}

			queryUnits[index] = upCased;
		}

		uint16 hash = ExFatInternal::NameHash(std::span<const uint16>(queryUnits.data(), count));
		DirectoryCursor cursor = StartCursor(directory);
		while (true) {
			EntrySet set;
			status = NextSet(cursor, set);
			if (status == ResultStatus::notFound) {
				return ResultStatus::ok;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			if (set.kind != SetKind::file || set.nameUnitCount != count || set.nameHash != hash) {
				continue;
			}

			bool equal = true;
			for (uint32 index = 0; index < count && equal; index++) {
				uint16 upCased = 0;
				status = UpCaseUnit(setUnits[index], upCased);
				if (status != ResultStatus::ok) {
					return status;
				}

				equal = upCased == queryUnits[index];
			}

			if (equal) {
				resolved = ResolvedEntry{};
				resolved.set = set;
				found = true;
				return ResultStatus::ok;
			}
		}
	}


	// Resolves a path to its entry. The root is a resolved entry with root set. A path is absolute, its components are separated by
	// '/', and '.' and '..' are invalidParameter.
	ResultStatus Resolve(std::string_view path, ResolvedEntry& resolved) {
		resolved = ResolvedEntry{};
		std::string_view rest = path;
		while (!rest.empty() && rest.front() == '/') {
			rest.remove_prefix(1);
		}

		if (rest.empty()) {
			resolved.root = true;
			resolved.set.attributes = ExFatInternal::AttrDirectory;
			return ResultStatus::ok;
		}

		DirRef current = RootReference();
		while (true) {
			std::size_t slash = rest.find('/');
			bool last = slash == std::string_view::npos;
			std::string_view component = last ? rest : rest.substr(0, slash);
			if (component == "." || component == "..") {
				return ResultStatus::invalidParameter;
			}

			ResolvedEntry found;
			bool matched = false;
			ResultStatus status = FindEntry(current, component, found, matched);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (!matched) {
				return ResultStatus::noSuchFileOrDirectory;
			}

			if (last) {
				resolved = found;
				return ResultStatus::ok;
			}

			if (!IsDirectory(found.set.attributes)) {
				return ResultStatus::notDirectory;
			}

			current = ReferenceOf(found);
			rest.remove_prefix(slash + 1);
			while (!rest.empty() && rest.front() == '/') {
				rest.remove_prefix(1);
			}

			if (rest.empty()) {
				resolved = found;
				return ResultStatus::ok;
			}
		}
	}


	// Reads the boot sector's fields, the boot checksum and the root directory of a volume that the probe named exFAT. The device
	// is set by the caller, and the caller clears it when this fails.
	ResultStatus MountVolume(uint32 blockBytes, uint64 volumeBytes) {
		uint32 shift = sector[108];
		uint32 bytesOfSector = 1U << shift;
		if (bytesOfSector > SectorBytes || bytesOfSector < blockBytes) {
			return ResultStatus::notSupported;
		}

		ResultStatus status = device->Read(0, std::span<uint8>(sector.data(), bytesOfSector));
		if (status != ResultStatus::ok) {
			return status;
		}

		ExFatInternal::BootSector boot = ExFatInternal::ParseBootSector(std::span<const uint8>(sector.data(), bytesOfSector));
		status = CheckBootFields(boot, shift, bytesOfSector, volumeBytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		deviceBlockBytes = blockBytes;
		deviceBlockShift = 0;
		while ((1U << deviceBlockShift) < blockBytes) {
			deviceBlockShift++;
		}

		sectorBytes = bytesOfSector;
		sectorShift = shift;
		blockShift = shift - deviceBlockShift;
		clusterShift = shift + boot.sectorsPerClusterShift;
		sectorsPerClusterShift = boot.sectorsPerClusterShift;
		volumeLength = boot.volumeLength;
		fatOffset = boot.fatOffset;
		clusterHeapOffset = boot.clusterHeapOffset;
		clusterCount = boot.clusterCount;
		rootFirstCluster = boot.rootFirstCluster;

		status = VerifyBootChecksum();
		if (status != ResultStatus::ok) {
			return status;
		}

		return ReadRootDirectory();
	}


	// The boot sector fields that section 3.1 gives a valid range for, and the ones that bound the layout. The probe has checked the
	// signature, the jump, the name, MustBeZero, the sector and cluster shifts and the FAT count.
	ResultStatus CheckBootFields(const ExFatInternal::BootSector& boot, uint32 shift, uint32 bytesOfSector, uint64 volumeBytes) const {
		if ((boot.revision >> 8) != 1) {
			return ResultStatus::notRecognized;
		}

		if (boot.percentInUse > 100 && boot.percentInUse != 0xFF) {
			return ResultStatus::notRecognized;
		}

		if (boot.numberOfFats == 2) {
			return ResultStatus::notSupported;
		}

		if ((boot.volumeFlags & 0x0001) != 0) {
			return ResultStatus::notRecognized;
		}

		if (boot.volumeLength < (static_cast<uint64>(ExFatInternal::MinimumVolumeBytes) >> shift) || boot.volumeLength > volumeBytes / bytesOfSector) {
			return ResultStatus::notRecognized;
		}

		if (boot.fatOffset < 24) {
			return ResultStatus::notRecognized;
		}

		if (boot.clusterCount < 1 || boot.clusterCount > ExFatInternal::MaxClusterCount) {
			return ResultStatus::notRecognized;
		}

		uint64 fatBytes = (static_cast<uint64>(boot.clusterCount) + 2) * 4;
		uint64 minimumFatLength = (fatBytes + bytesOfSector - 1) >> shift;
		if (boot.fatLength < minimumFatLength) {
			return ResultStatus::notRecognized;
		}

		uint64 heapStart = static_cast<uint64>(boot.fatOffset) + boot.fatLength;
		if (boot.clusterHeapOffset < heapStart) {
			return ResultStatus::notRecognized;
		}

		uint64 heapSectors = static_cast<uint64>(boot.clusterCount) << boot.sectorsPerClusterShift;
		if (static_cast<uint64>(boot.clusterHeapOffset) + heapSectors > boot.volumeLength) {
			return ResultStatus::notRecognized;
		}

		if (boot.rootFirstCluster < ExFatInternal::FirstCluster || boot.rootFirstCluster > static_cast<uint64>(boot.clusterCount) + 1) {
			return ResultStatus::notRecognized;
		}

		return ResultStatus::ok;
	}


	// The boot checksum of sectors 0 to 10, and the checksum sector 11, which must repeat it. Sector 0 is in the sector buffer, as the
	// mount read it. The bytes VolumeFlags and PercentInUse are not in the sum (section 3.4).
	ResultStatus VerifyBootChecksum() {
		uint32 checksum = 0;
		for (uint32 index = 0; index < sectorBytes; index++) {
			if (index == 106 || index == 107 || index == 112) {
				continue;
			}

			checksum = ExFatInternal::BootChecksumStep(checksum, sector[index]);
		}

		for (uint32 sectorIndex = 1; sectorIndex < ExFatInternal::BootChecksumSectors; sectorIndex++) {
			ResultStatus status = ReadSector(sectorIndex);
			if (status != ResultStatus::ok) {
				return status;
			}

			for (uint32 index = 0; index < sectorBytes; index++) {
				checksum = ExFatInternal::BootChecksumStep(checksum, sector[index]);
			}
		}

		ResultStatus status = ReadSector(ExFatInternal::BootChecksumSector);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (uint32 offset = 0; offset < sectorBytes; offset += 4) {
			if (ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, offset) != checksum) {
				return ResultStatus::invalidData;
			}
		}

		return ResultStatus::ok;
	}


	// Reads the root directory and takes the bitmap, the up-case table and the label from it. The bitmap and the up-case table are
	// required, and a second one of either is invalid. The table is verified here, once, so every later lookup can trust it.
	ResultStatus ReadRootDirectory() {
		ResultStatus rootChain = CheckRootChain();
		if (rootChain != ResultStatus::ok) {
			return rootChain;
		}

		DirectoryCursor cursor = StartCursor(RootReference());
		bool bitmapFound = false;
		bool upCaseFound = false;
		bool labelFound = false;
		EntrySet upCase;
		while (true) {
			EntrySet set;
			ResultStatus status = NextSet(cursor, set);
			if (status == ResultStatus::notFound) {
				break;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			if (set.kind == SetKind::bitmap) {
				if (bitmapFound) {
					return ResultStatus::invalidData;
				}

				bitmapFound = true;
				uint64 minimumBytes = (static_cast<uint64>(clusterCount) + 7) / 8;
				if (set.firstCluster < ExFatInternal::FirstCluster || set.firstCluster > clusterCount + 1 || set.dataLength < minimumBytes) {
					return ResultStatus::invalidData;
				}
			} else if (set.kind == SetKind::upCaseTable) {
				if (upCaseFound) {
					return ResultStatus::invalidData;
				}

				upCaseFound = true;
				upCase = set;
				if (set.firstCluster < ExFatInternal::FirstCluster || set.firstCluster > clusterCount + 1 || (set.dataLength & 1) != 0) {
					return ResultStatus::invalidData;
				}

				if (set.dataLength < ExFatInternal::MinimumUpCaseBytes || set.dataLength > ExFatInternal::MaxUpCaseBytes) {
					return ResultStatus::invalidData;
				}
			} else if (set.kind == SetKind::volumeLabel) {
				if (labelFound) {
					return ResultStatus::invalidData;
				}

				labelFound = true;
				labelUnitCount = set.nameUnitCount;
				for (uint32 index = 0; index < labelUnitCount; index++) {
					labelUnits[index] = setUnits[index];
				}
			}
		}

		if (!bitmapFound || !upCaseFound) {
			return ResultStatus::invalidData;
		}

		upCaseFirstCluster = upCase.firstCluster;
		upCaseDataLength = upCase.dataLength;
		upCaseCachedIndex = 0;
		upCaseCachedCluster = upCase.firstCluster;
		return VerifyUpCaseTable(upCase.tableChecksum);
	}


	// The table checksum of the up-case table (section 7.2.2), over DataLength bytes, and the mandatory mappings of its first 128
	// units (section 7.2.5): the lower-case ASCII letters map to the upper-case ones and every other unit maps to itself.
	ResultStatus VerifyUpCaseTable(uint32 expectedChecksum) {
		uint32 checksum = 0;
		uint64 remaining = upCaseDataLength;
		uint64 index = 0;
		uint8 low = 0;
		uint32 cluster = upCaseFirstCluster;
		for (uint32 clusterIndex = 0; remaining > 0; clusterIndex++) {
			if (clusterIndex > clusterCount) {
				return ResultStatus::invalidData;
			}

			if (clusterIndex > 0) {
				uint32 next = 0;
				ResultStatus status = FatNext(cluster, next);
				if (status == ResultStatus::notFound) {
					return ResultStatus::invalidData;
				}

				if (status != ResultStatus::ok) {
					return status;
				}

				cluster = next;
			}

			for (uint32 sectorInCluster = 0; sectorInCluster < (ClusterBytes() >> sectorShift) && remaining > 0; sectorInCluster++) {
				ResultStatus status = ReadSector(DataSectorIndex(cluster, sectorInCluster));
				if (status != ResultStatus::ok) {
					return status;
				}

				for (uint32 offset = 0; offset < sectorBytes && remaining > 0; offset++) {
					uint8 value = sector[offset];
					checksum = ExFatInternal::TableChecksumStep(checksum, value);
					if (index < ExFatInternal::MinimumUpCaseBytes) {
						if ((index & 1) == 0) {
							low = value;
						} else {
							uint32 unit = static_cast<uint32>(index >> 1);
							uint32 actual = static_cast<uint32>(low) | (static_cast<uint32>(value) << 8);
							uint32 expected = (unit >= static_cast<uint32>('a') && unit <= static_cast<uint32>('z')) ? unit - 32 : unit;
							if (actual != expected) {
								return ResultStatus::invalidData;
							}
						}
					}

					index++;
					remaining--;
				}
			}
		}

		return checksum == expectedChecksum ? ResultStatus::ok : ResultStatus::invalidData;
	}
};
