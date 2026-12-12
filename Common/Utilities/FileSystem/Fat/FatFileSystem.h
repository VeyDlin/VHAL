#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/FileSystem/Fat/FatFormat.h>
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
#include <type_traits>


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
//
// CacheFatSector keeps one FAT sector of the first FAT copy in a buffer of its own, with its sector index. Following a cluster
// chain reads the FAT once per cluster, and one FAT sector holds 128 FAT32 entries or 256 FAT16 entries, so the cache turns
// most of those reads into copies from RAM. It costs SectorBytes of RAM and an index. It is never the sector buffer, so no
// other code path can leave stale bytes in it: every write of the cached sector updates it or drops it, and mount and unmount
// drop it. The second FAT copy is never read from the cache. Off, the module has no cache and no cache code.
template<uint32 SectorBytes = 512, uint32 MaxOpenFiles = 4, uint32 MaxOpenDirectories = 2, uint32 MaxPathBytes = 128, uint32 MaxNameBytes = 256, bool Writable = true, bool CacheFatSector = false>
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
		uint32 setSector = 0;
		uint32 setOffset = 0;
		uint32 setCount = 0;
		bool root = false;
	};


	// The FAT sector cache when CacheFatSector is on: a copy of one sector of the first FAT copy, and the sector's index.
	struct FatSectorCacheState {
		std::array<uint8, SectorBytes> bytes{};
		uint32 sectorIndex = 0;
		bool valid = false;
	};


	// The cache when CacheFatSector is off: an empty type, so the module carries no cache.
	struct NoFatSectorCache {
	};


	IBlockDevice* device = nullptr;
	FatInternal::Layout layout;
	uint32 deviceBlockSize = 0;
	uint32 sectorShift = 0;
	uint32 blockShift = 0;
	uint32 clusterShift = 0;
	bool mounted = false;
	bool readOnly = false;
	std::array<uint8, SectorBytes> sector{};
	std::array<FileSlot, MaxOpenFiles> files{};
	std::array<DirectorySlot, MaxOpenDirectories> directories{};
	std::array<uint16, FatInternal::MaxLongNameUnits + 13> longName{};
	std::array<char, MaxNameBytes> name{};
	uint32 nameLength = 0;
	bool nameTruncated = false;
	uint32 nextFreeCluster = 2;
	uint32 entrySetSector = 0;
	uint32 entrySetOffset = 0;
	uint32 entrySetCount = 0;
	[[no_unique_address]] std::conditional_t<CacheFatSector, FatSectorCacheState, NoFatSectorCache> fatSectorCache{};


	// The FSInfo hints of FAT32 ("FSInfo Sector Structure" of the FAT specification), kept by a writable build only. sectorIndex names the
	// FSInfo sector, or is 0 when the volume has none or its signatures do not match. freeClusterCount is the count while it is known, and
	// FatInternal::FsInfoUnknown otherwise: every allocation and free adjusts a known count. changed says that the count or the next free
	// hint moved since the sector was last written, so a flush writes it only then.
	struct FsInfoState {
		uint32 sectorIndex = 0;
		uint32 freeClusterCount = FatInternal::FsInfoUnknown;
		bool changed = false;
	};


	// The FSInfo state of a build that never writes: an empty type, so the read-only build carries no hints.
	struct NoFsInfoState {
	};


	[[no_unique_address]] std::conditional_t<Writable, FsInfoState, NoFsInfoState> fsInfo{};


public:
	// Writes an empty FAT volume onto device, of the type the options name or the type the cluster count gives. The formatter is not a
	// virtual of IFileSystem: a build that never calls Format links none of the formatter. Volume::Format calls this.
	static ResultStatus Format(IBlockDevice& device, const FatFormatOptions& options) {
		return FatFormat::Format(device, options);
	}


	ResultStatus Mount(IBlockDevice& volume, MountOptions options = {}) override {
		if (mounted) {
			return ResultStatus::deviceOrResourceBusy;
		}

		// The medium may be a different one than before, so the cached FAT sector is dropped before anything is read.
		InvalidateFatSector();
		ResultStatus status = volume.IsPresent();
		if (status != ResultStatus::ok) {
			return status;
		}

		deviceBlockSize = volume.GetBlockSize();
		if (deviceBlockSize < 512 || deviceBlockSize > SectorBytes || (deviceBlockSize & (deviceBlockSize - 1)) != 0) {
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
		uint32 bytesPerSector = parsed.bytesPerSector;
		sectorShift = bytesPerSector == 512 ? 9 : bytesPerSector == 1024 ? 10 : bytesPerSector == 2048 ? 11 : 12;
		parsed.rootDirSectors = parsed.rootEntries == 0 ? 0 : (parsed.rootEntries * 32 + bytesPerSector - 1) >> sectorShift;
		uint64 firstDataSector = static_cast<uint64>(parsed.reservedSectors) + static_cast<uint64>(parsed.fatCount) * parsed.fatSectors + parsed.rootDirSectors;
		if (firstDataSector >= parsed.totalSectors || firstDataSector > 0xFFFFFFFFull) {
			return ResultStatus::notRecognized;
		}

		parsed.firstDataSector = static_cast<uint32>(firstDataSector);
		uint32 sectorsPerCluster = parsed.sectorsPerCluster;
		parsed.spcShift = sectorsPerCluster == 1 ? 0 : sectorsPerCluster == 2 ? 1 : sectorsPerCluster == 4 ? 2 : sectorsPerCluster == 8 ? 3 : sectorsPerCluster == 16 ? 4 : sectorsPerCluster == 32 ? 5 : sectorsPerCluster == 64 ? 6 : 7;
		parsed.clusterCount = (parsed.totalSectors - parsed.firstDataSector) >> parsed.spcShift;
		if (parsed.clusterCount == 0) {
			return ResultStatus::notRecognized;
		}

		if (parsed.IsFat32()) {
			parsed.rootCluster = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, 44);
			if (parsed.rootCluster < 2 || parsed.rootCluster > parsed.MaxCluster()) {
				return ResultStatus::notRecognized;
			}
		}

		if (bytesPerSector < deviceBlockSize || bytesPerSector > SectorBytes || (bytesPerSector & (deviceBlockSize - 1)) != 0) {
			return ResultStatus::notSupported;
		}

		// The data-sector sum stays 32 bits only while the last cluster's last sector fits the volume; the block index stays
		// 32 bits only while the total sector count fits the device's blocks after the block shift.
		uint32 blockSizeShift = deviceBlockSize <= 512 ? 9 : deviceBlockSize <= 1024 ? 10 : deviceBlockSize <= 2048 ? 11 : 12;
		blockShift = sectorShift - blockSizeShift;
		clusterShift = sectorShift + parsed.spcShift;
		uint32 dataSectors = parsed.totalSectors - parsed.firstDataSector;
		uint32 lastOffset = ((parsed.clusterCount - 1) << parsed.spcShift) + (sectorsPerCluster - 1);
		if (lastOffset >= dataSectors) {
			return ResultStatus::notRecognized;
		}

		if (parsed.totalSectors > (volume.GetBlockCount() >> blockShift)) {
			return ResultStatus::notRecognized;
		}

		ResultStatus protection = volume.IsReadOnly();
		if (protection != ResultStatus::ok && protection != ResultStatus::readOnly) {
			return protection;
		}

		uint32 fsInfoHint = ByteOrderCodec::Get<uint16, ByteOrder::little>(sector, FatInternal::Fat32FsInfoOffset);
		layout = parsed;
		readOnly = options.readOnly || protection == ResultStatus::readOnly;
		files = {};
		directories = {};
		device = &volume;
		mounted = true;
		if constexpr (Writable) {
			status = LoadFsInfo(fsInfoHint);
			if (status != ResultStatus::ok) {
				mounted = false;
				device = nullptr;
				return status;
			}
		}

		return ResultStatus::ok;
	}


	ResultStatus Unmount() override {
		if (!mounted) {
			return ResultStatus::noInit;
		}

		// The volume is released even when the hints could not be written, and the write's status is returned.
		ResultStatus flush = ResultStatus::ok;
		if constexpr (Writable) {
			flush = FlushFsInfo();
		}

		InvalidateFatSector();
		files = {};
		directories = {};
		mounted = false;
		device = nullptr;
		return flush;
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

		if ((HasMode(mode, OpenMode::truncate) || HasMode(mode, OpenMode::append)) && !HasMode(mode, OpenMode::write)) {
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
		}

		ResolvedEntry resolved;
		status = Resolve(path, resolved);
		if (status != ResultStatus::ok) {
			if (status == ResultStatus::noSuchFileOrDirectory && HasMode(mode, OpenMode::create)) {
				return CreateFile(path, mode, handle);
			}

			return status;
		}

		if (resolved.root || resolved.entry.IsDirectory()) {
			return ResultStatus::isDirectory;
		}

		uint32 firstCluster = EntryCluster(resolved.entry);
		status = CheckFileCluster(firstCluster, resolved.entry.size);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (HasMode(mode, OpenMode::truncate) && (FileEntryOpen(resolved.sector, resolved.offset) || FileChainOpen(firstCluster))) {
			return ResultStatus::deviceOrResourceBusy;
		}

		uint32 slot = FindFreeFileSlot();
		if (slot == MaxOpenFiles) {
			return ResultStatus::tooManyOpenFiles;
		}

		FileSlot& file = files[slot];
		file = FileSlot{};
		file.active = true;
		file.generation = AllocateGeneration();
		file.firstCluster = firstCluster;
		file.cluster = file.firstCluster;
		file.clusterIndex = 0;
		file.size = resolved.entry.size;
		file.position = HasMode(mode, OpenMode::append) ? file.size : 0;
		file.readable = HasMode(mode, OpenMode::read);
		file.writable = HasMode(mode, OpenMode::write) || HasMode(mode, OpenMode::truncate) || HasMode(mode, OpenMode::append);
		file.append = HasMode(mode, OpenMode::append);
		file.entrySector = resolved.sector;
		file.entryOffset = resolved.offset;
		handle.index = static_cast<uint16>(slot);
		handle.generation = file.generation;
		if (HasMode(mode, OpenMode::truncate)) {
			status = TruncateFile(file);
			if (status != ResultStatus::ok) {
				file.active = false;
				return status;
			}
		}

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
			uint32 clusterIndex = static_cast<uint32>(file->position >> clusterShift);
			status = PositionCluster(*file, clusterIndex);
			if (status != ResultStatus::ok) {
				bytesRead = done;
				return status;
			}

			uint32 inCluster = static_cast<uint32>(file->position & (layout.ClusterBytes() - 1));
			uint32 sectorInCluster = inCluster >> sectorShift;
			uint32 inSector = inCluster & (layout.bytesPerSector - 1);
			if (inSector == 0 && total - done >= layout.bytesPerSector) {
				std::size_t run = 0;
				status = ReadRun(*file, data.subspan(done, total - done), run);
				if (status != ResultStatus::ok) {
					bytesRead = done;
					return status;
				}

				file->position += run;
				done += run;
				continue;
			}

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
		bytesWritten = 0;
		ResultStatus status = CheckWritable();
		if (status != ResultStatus::ok) {
			return status;
		}

		FileSlot* file = FindFile(handle);
		if (file == nullptr) {
			return ResultStatus::badFileNumber;
		}

		if (!file->writable) {
			return ResultStatus::accessError;
		}

		if (file->append) {
			file->position = file->size;
		}

		return WriteData(*file, data, bytesWritten);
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

		if constexpr (Writable) {
			return FlushFsInfo();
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
		ResultStatus status = CheckWritable();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (from.size() > MaxPathBytes || to.size() > MaxPathBytes) {
			return ResultStatus::fileNameTooLong;
		}

		ResolvedEntry source;
		status = Resolve(from, source);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (source.root) {
			return ResultStatus::permissionDenied;
		}

		uint32 sourceCluster = EntryCluster(source.entry);
		if (source.entry.IsDirectory()) {
			if (sourceCluster < 2 || sourceCluster > layout.MaxCluster()) {
				return ResultStatus::invalidData;
			}

			if (DirectoryHasOpenFile(sourceCluster) || DirectoryOpen(sourceCluster)) {
				return ResultStatus::deviceOrResourceBusy;
			}
		} else {
			status = CheckFileCluster(sourceCluster, source.entry.size);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (FileEntryOpen(source.sector, source.offset) || FileChainOpen(sourceCluster)) {
				return ResultStatus::deviceOrResourceBusy;
			}
		}

		ResolvedEntry existing;
		status = Resolve(to, existing);
		if (status == ResultStatus::ok) {
			return ResultStatus::fileExists;
		}

		if (status != ResultStatus::noSuchFileOrDirectory) {
			return status;
		}

		DirRef targetParent;
		std::string_view leaf;
		status = ResolveParent(to, targetParent, leaf);
		if (status != ResultStatus::ok) {
			return status;
		}

		bool sameParent = targetParent.fixedRoot == source.parent.fixedRoot && targetParent.cluster == source.parent.cluster;
		if (source.entry.IsDirectory() && !sameParent) {
			return ResultStatus::notSupported;
		}

		std::array<std::array<uint8, 32>, FatInternal::MaxLongNameEntries + 1> slots{};
		uint32 slotCount = 0;
		status = BuildNameEntries(leaf, targetParent, source.entry.attributes, sourceCluster, source.entry.size, slots, slotCount);
		if (status != ResultStatus::ok) {
			return status;
		}

		FatInternal::DirEntry shortEntry = FatInternal::ParseEntry(std::span<const uint8>(slots[slotCount - 1]));
		shortEntry.writeDate = source.entry.writeDate;
		shortEntry.writeTime = source.entry.writeTime;
		FatInternal::StoreEntry(std::span<uint8>(slots[slotCount - 1]), shortEntry);

		uint32 shortSector = 0;
		uint32 shortOffset = 0;
		status = WriteSlots(targetParent, slots, slotCount, shortSector, shortOffset);
		if (status != ResultStatus::ok) {
			return status;
		}

		return DeleteEntrySet(source);
	}


	ResultStatus Remove(std::string_view path) override {
		ResultStatus status = CheckWritable();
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

		if (resolved.root) {
			return ResultStatus::permissionDenied;
		}

		if (resolved.entry.IsDirectory()) {
			return RemoveDirectory(path);
		}

		uint32 firstCluster = EntryCluster(resolved.entry);
		if (FileEntryOpen(resolved.sector, resolved.offset) || FileChainOpen(firstCluster)) {
			return ResultStatus::deviceOrResourceBusy;
		}

		status = DeleteEntrySet(resolved);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (firstCluster >= 2 && firstCluster <= layout.MaxCluster()) {
			return FreeChain(firstCluster);
		}

		return ResultStatus::ok;
	}


	ResultStatus MakeDirectory(std::string_view path) override {
		ResultStatus status = CheckWritable();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (path.size() > MaxPathBytes) {
			return ResultStatus::fileNameTooLong;
		}

		DirRef parent;
		std::string_view leaf;
		status = ResolveParent(path, parent, leaf);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (leaf.size() > MaxNameBytes) {
			return ResultStatus::fileNameTooLong;
		}

		ResolvedEntry existing;
		status = FindEntry(parent, leaf, existing);
		if (status == ResultStatus::ok) {
			return ResultStatus::fileExists;
		}

		if (status != ResultStatus::noSuchFileOrDirectory) {
			return status;
		}

		uint32 cluster = 0;
		status = AllocateCluster(cluster);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ZeroCluster(cluster);
		if (status != ResultStatus::ok) {
			return status;
		}

		FatInternal::DirEntry dot;
		dot.name = {'.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
		dot.attributes = FatInternal::AttrDirectory;
		dot.writeDate = FatInternal::DefaultWriteDate;
		dot.firstClusterHigh = static_cast<uint16>(cluster >> 16);
		dot.firstClusterLow = static_cast<uint16>(cluster & 0xFFFF);
		status = WriteEntryAt(layout.DataSector(cluster, 0), 0, dot);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 parentCluster = 0;
		if (!parent.fixedRoot && !(layout.IsFat32() && parent.cluster == layout.rootCluster)) {
			parentCluster = parent.cluster;
		}

		FatInternal::DirEntry dotDot = dot;
		dotDot.name = {'.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
		dotDot.firstClusterHigh = static_cast<uint16>(parentCluster >> 16);
		dotDot.firstClusterLow = static_cast<uint16>(parentCluster & 0xFFFF);
		status = WriteEntryAt(layout.DataSector(cluster, 0), 32, dotDot);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::array<std::array<uint8, 32>, FatInternal::MaxLongNameEntries + 1> slots{};
		uint32 slotCount = 0;
		status = BuildNameEntries(leaf, parent, FatInternal::AttrDirectory, cluster, 0, slots, slotCount);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 shortSector = 0;
		uint32 shortOffset = 0;
		return WriteSlots(parent, slots, slotCount, shortSector, shortOffset);
	}


	ResultStatus RemoveDirectory(std::string_view path) override {
		ResultStatus status = CheckWritable();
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

		if (resolved.root) {
			return ResultStatus::permissionDenied;
		}

		if (!resolved.entry.IsDirectory()) {
			return ResultStatus::notDirectory;
		}

		uint32 cluster = EntryCluster(resolved.entry);
		if (cluster < 2 || cluster > layout.MaxCluster()) {
			return ResultStatus::invalidData;
		}

		if (DirectoryHasOpenFile(cluster) || DirectoryOpen(cluster)) {
			return ResultStatus::deviceOrResourceBusy;
		}

		status = DirectoryIsEmpty(cluster);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = DeleteEntrySet(resolved);
		if (status != ResultStatus::ok) {
			return status;
		}

		return FreeChain(cluster);
	}


private:
	ResultStatus CheckWritable() const {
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

		return ResultStatus::ok;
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


	// A volume sector. The sector number is bounded against the volume, and the total sector count against the device's
	// blocks, so the block shift fits 32 bits.
	ResultStatus ReadSector(uint32 sectorIndex) {
		return ReadSectorInto(sectorIndex, std::span<uint8>(sector.data(), layout.bytesPerSector));
	}


	ResultStatus ReadSectorInto(uint32 sectorIndex, std::span<uint8> bytes) {
		if (sectorIndex >= layout.totalSectors) {
			return ResultStatus::invalidData;
		}

		uint32 block = sectorIndex << blockShift;
		if (block >= device->GetBlockCount()) {
			return ResultStatus::outOfRange;
		}

		return device->Read(block, bytes);
	}


	ResultStatus WriteSector(uint32 sectorIndex) {
		if (sectorIndex >= layout.totalSectors) {
			return ResultStatus::invalidData;
		}

		uint32 block = sectorIndex << blockShift;
		if (block >= device->GetBlockCount()) {
			return ResultStatus::outOfRange;
		}

		// Every write of the cached sector drops the copy before the device write, so a write that fails part way cannot
		// leave the copy behind the medium. Only the FAT write path stores the sector again, after its write succeeded.
		if constexpr (CacheFatSector) {
			if (fatSectorCache.sectorIndex == sectorIndex) {
				fatSectorCache.valid = false;
			}
		}

		return device->Write(block, std::span<const uint8>(sector.data(), layout.bytesPerSector));
	}


	// Drops the cached FAT sector. Mount and unmount call it; a write of the cached sector drops it through WriteSector.
	void InvalidateFatSector() {
		if constexpr (CacheFatSector) {
			fatSectorCache.valid = false;
		}
	}


	// Makes the cache hold the first FAT copy's sector. A hit does nothing; a miss reads the device into the cache's own
	// buffer, so the shared sector buffer is left as it was. A failed read leaves the cache invalid.
	ResultStatus LoadFatSector(uint32 sectorIndex) {
		if (fatSectorCache.valid && fatSectorCache.sectorIndex == sectorIndex) {
			return ResultStatus::ok;
		}

		fatSectorCache.valid = false;
		ResultStatus status = ReadSectorInto(sectorIndex, std::span<uint8>(fatSectorCache.bytes.data(), layout.bytesPerSector));
		if (status != ResultStatus::ok) {
			return status;
		}

		fatSectorCache.sectorIndex = sectorIndex;
		fatSectorCache.valid = true;
		return ResultStatus::ok;
	}


	// Keeps a copy of the FAT sector that was just written, which is what the shared sector buffer holds.
	void StoreFatSector(uint32 sectorIndex) {
		if constexpr (CacheFatSector) {
			std::copy_n(sector.begin(), layout.bytesPerSector, fatSectorCache.bytes.begin());
			fatSectorCache.sectorIndex = sectorIndex;
			fatSectorCache.valid = true;
		}
	}


	// The sector a FAT read takes its bytes from: the cache when the option is on, else the shared sector buffer.
	ResultStatus ReadFatSector(uint32 sectorIndex) {
		if constexpr (CacheFatSector) {
			return LoadFatSector(sectorIndex);
		} else {
			return ReadSector(sectorIndex);
		}
	}


	std::array<uint8, SectorBytes>& FatReadBuffer() {
		if constexpr (CacheFatSector) {
			return fatSectorCache.bytes;
		} else {
			return sector;
		}
	}


	// The FAT sector and the byte within it of a cluster's entry. A FAT12 or FAT16 offset is small because the type bounds
	// the cluster count. A FAT32 offset would be cluster*4; the sector is cluster >> (sectorShift - 2) and the byte is the
	// masked low bits shifted back, so neither product can overflow.
	void FatEntryPosition(uint32 cluster, uint32& sectorInFat, uint32& inSector) const {
		if (layout.type == FileSystemType::fat12) {
			uint32 offset = cluster + (cluster >> 1);
			sectorInFat = offset >> sectorShift;
			inSector = offset & (layout.bytesPerSector - 1);
		} else if (layout.type == FileSystemType::fat16) {
			sectorInFat = cluster >> (sectorShift - 1);
			inSector = (cluster & ((layout.bytesPerSector >> 1) - 1)) << 1;
		} else {
			sectorInFat = cluster >> (sectorShift - 2);
			inSector = (cluster & ((layout.bytesPerSector >> 2) - 1)) << 2;
		}
	}


	ResultStatus ReadFatEntryBytes(uint32 sectorInFat, uint32 inSector, std::span<uint8> out) {
		uint32 done = 0;
		while (done < out.size()) {
			if (sectorInFat >= layout.fatSectors) {
				return ResultStatus::invalidData;
			}

			std::size_t chunk = std::min<std::size_t>(out.size() - done, layout.bytesPerSector - inSector);
			ResultStatus status = ReadFatSector(layout.reservedSectors + sectorInFat);
			if (status != ResultStatus::ok) {
				return status;
			}

			std::copy_n(FatReadBuffer().begin() + static_cast<std::ptrdiff_t>(inSector), chunk, out.begin() + static_cast<std::ptrdiff_t>(done));
			done += static_cast<uint32>(chunk);
			sectorInFat++;
			inSector = 0;
		}

		return ResultStatus::ok;
	}


	// Writes a byte range of one FAT entry to every FAT copy. The first copy's sector is read, changed and written, so the
	// copies stay in step and a divergent second copy is repaired.
	ResultStatus WriteFatEntryBytes(uint32 sectorInFat, uint32 inSector, std::span<const uint8> data) {
		uint32 done = 0;
		while (done < data.size()) {
			if (sectorInFat >= layout.fatSectors) {
				InvalidateFatSector();
				return ResultStatus::invalidData;
			}

			std::size_t chunk = std::min<std::size_t>(data.size() - done, layout.bytesPerSector - inSector);
			ResultStatus status = ReadSector(layout.reservedSectors + sectorInFat);
			if (status != ResultStatus::ok) {
				InvalidateFatSector();
				return status;
			}

			std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(done), chunk, sector.begin() + static_cast<std::ptrdiff_t>(inSector));
			status = WriteSector(layout.reservedSectors + sectorInFat);
			if (status != ResultStatus::ok) {
				InvalidateFatSector();
				return status;
			}

			// The first copy's sector now holds the new bytes, so the cache takes them. The mirror writes below are other
			// sectors, which the cache never holds.
			if constexpr (CacheFatSector) {
				StoreFatSector(layout.reservedSectors + sectorInFat);
			}

			for (uint32 copy = 1; copy < layout.fatCount; copy++) {
				status = WriteSector(layout.reservedSectors + copy * layout.fatSectors + sectorInFat);
				if (status != ResultStatus::ok) {
					InvalidateFatSector();
					return status;
				}
			}

			done += static_cast<uint32>(chunk);
			sectorInFat++;
			inSector = 0;
		}

		return ResultStatus::ok;
	}


	ResultStatus FatSet(uint32 cluster, uint32 value) {
		if (cluster < 2 || cluster > layout.MaxCluster()) {
			return ResultStatus::outOfRange;
		}

		uint32 sectorInFat = 0;
		uint32 inSector = 0;
		FatEntryPosition(cluster, sectorInFat, inSector);
		if (layout.type == FileSystemType::fat12) {
			uint8 raw[2] = {};
			ResultStatus status = ReadFatEntryBytes(sectorInFat, inSector, raw);
			if (status != ResultStatus::ok) {
				return status;
			}

			uint16 pair = static_cast<uint16>(raw[0] | (static_cast<uint16>(raw[1]) << 8));
			if ((cluster & 1) != 0) {
				pair = static_cast<uint16>((pair & 0x000F) | ((value & 0x0FFF) << 4));
			} else {
				pair = static_cast<uint16>((pair & 0xF000) | (value & 0x0FFF));
			}

			raw[0] = static_cast<uint8>(pair & 0xFF);
			raw[1] = static_cast<uint8>(pair >> 8);
			return WriteFatEntryBytes(sectorInFat, inSector, raw);
		}

		if (layout.type == FileSystemType::fat16) {
			uint8 raw[2] = {static_cast<uint8>(value & 0xFF), static_cast<uint8>((value >> 8) & 0xFF)};
			return WriteFatEntryBytes(sectorInFat, inSector, raw);
		}

		uint8 raw[4] = {};
		ResultStatus status = ReadFatEntryBytes(sectorInFat, inSector, raw);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 old = static_cast<uint32>(raw[0]) | (static_cast<uint32>(raw[1]) << 8) | (static_cast<uint32>(raw[2]) << 16) | (static_cast<uint32>(raw[3]) << 24);
		uint32 merged = (old & 0xF0000000u) | (value & 0x0FFFFFFFu);
		raw[0] = static_cast<uint8>(merged & 0xFF);
		raw[1] = static_cast<uint8>((merged >> 8) & 0xFF);
		raw[2] = static_cast<uint8>((merged >> 16) & 0xFF);
		raw[3] = static_cast<uint8>((merged >> 24) & 0xFF);
		return WriteFatEntryBytes(sectorInFat, inSector, raw);
	}


	// Reads the FSInfo sector at the mount. The hints are taken only when the sector's three signatures match and the sector lies
	// before the data area; otherwise the volume has no hints to keep, and nothing is written to the FSInfo sector. A free count above
	// the cluster count is not trusted and stays unknown. The next free hint is used only when it names a data cluster.
	ResultStatus LoadFsInfo(uint32 fsInfoSector) {
		if constexpr (Writable) {
			fsInfo = FsInfoState{};
			if (layout.type != FileSystemType::fat32 || fsInfoSector == 0 || fsInfoSector >= layout.reservedSectors) {
				return ResultStatus::ok;
			}

			ResultStatus status = ReadSector(fsInfoSector);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, FatInternal::FsInfoLeadSignatureOffset) != FatInternal::FsInfoLeadSignature ||
				ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, FatInternal::FsInfoStructureSignatureOffset) != FatInternal::FsInfoStructureSignature ||
				ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, FatInternal::FsInfoTrailSignatureOffset) != FatInternal::FsInfoTrailSignature) {
				return ResultStatus::ok;
			}

			fsInfo.sectorIndex = fsInfoSector;
			uint32 freeCount = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, FatInternal::FsInfoFreeCountOffset);
			if (freeCount <= layout.clusterCount) {
				fsInfo.freeClusterCount = freeCount;
			}

			uint32 nextFree = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, FatInternal::FsInfoNextFreeOffset);
			if (nextFree >= 2 && nextFree <= layout.MaxCluster()) {
				nextFreeCluster = nextFree;
			}
		}

		return ResultStatus::ok;
	}


	// Writes the free count and the next free hint to the FSInfo sector, only when an allocation or a free moved them since the last
	// write. A volume without a usable FSInfo sector, or with nothing changed, makes no write. An unknown count is written as unknown.
	ResultStatus FlushFsInfo() {
		if constexpr (Writable) {
			if (fsInfo.sectorIndex == 0 || !fsInfo.changed) {
				return ResultStatus::ok;
			}

			ResultStatus status = ReadSector(fsInfo.sectorIndex);
			if (status != ResultStatus::ok) {
				return status;
			}

			ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::FsInfoFreeCountOffset, fsInfo.freeClusterCount);
			ByteOrderCodec::Put<uint32, ByteOrder::little>(sector, FatInternal::FsInfoNextFreeOffset, nextFreeCluster);
			status = WriteSector(fsInfo.sectorIndex);
			if (status != ResultStatus::ok) {
				return status;
			}

			fsInfo.changed = false;
		}

		return ResultStatus::ok;
	}


	// An allocation takes one cluster from a known count and moves the next free hint. The count becomes unknown if it was already 0.
	void NoteAllocation() {
		if constexpr (Writable) {
			if (fsInfo.sectorIndex == 0) {
				return;
			}

			if (fsInfo.freeClusterCount != FatInternal::FsInfoUnknown) {
				fsInfo.freeClusterCount = fsInfo.freeClusterCount > 0 ? fsInfo.freeClusterCount - 1 : FatInternal::FsInfoUnknown;
			}

			fsInfo.changed = true;
		}
	}


	// A free gives one cluster back to a known count. The next free hint does not move.
	void NoteFree() {
		if constexpr (Writable) {
			if (fsInfo.sectorIndex == 0) {
				return;
			}

			if (fsInfo.freeClusterCount != FatInternal::FsInfoUnknown) {
				fsInfo.freeClusterCount++;
				fsInfo.changed = true;
			}
		}
	}


	ResultStatus AllocateCluster(uint32& cluster) {
		uint32 start = nextFreeCluster >= 2 ? nextFreeCluster : 2;
		for (uint32 pass = 0; pass < 2; pass++) {
			uint32 begin = pass == 0 ? start : 2;
			uint32 end = pass == 0 ? layout.MaxCluster() : (start > 2 ? start - 1 : 1);
			for (uint32 candidate = begin; candidate <= end; candidate++) {
				uint32 value = 0;
				ResultStatus status = FatGet(candidate, value);
				if (status != ResultStatus::ok) {
					return status;
				}

				if (value == 0) {
					status = FatSet(candidate, layout.EndOfChain());
					if (status != ResultStatus::ok) {
						return status;
					}

					cluster = candidate;
					nextFreeCluster = candidate + 1;
					NoteAllocation();
					return ResultStatus::ok;
				}
			}
		}

		return ResultStatus::noSpaceLeftOnDevice;
	}


	ResultStatus FreeChain(uint32 first) {
		uint32 cluster = first;
		uint32 guard = 0;
		while (cluster >= 2 && cluster <= layout.MaxCluster()) {
			uint32 next = 0;
			ResultStatus status = FatGet(cluster, next);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = FatSet(cluster, 0);
			if (status != ResultStatus::ok) {
				return status;
			}

			NoteFree();
			if (layout.IsEndOfChain(next)) {
				return ResultStatus::ok;
			}

			if (next < 2 || next > layout.MaxCluster() || layout.IsBadCluster(next)) {
				return ResultStatus::invalidData;
			}

			guard++;
			if (guard > layout.clusterCount) {
				return ResultStatus::invalidData;
			}

			cluster = next;
		}

		return ResultStatus::ok;
	}


	ResultStatus ZeroCluster(uint32 cluster) {
		std::fill(sector.begin(), sector.begin() + layout.bytesPerSector, 0);
		for (uint32 index = 0; index < layout.sectorsPerCluster; index++) {
			ResultStatus status = WriteSector(layout.DataSector(cluster, index));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	ResultStatus WriteEntryBytesAt(uint32 sectorIndex, uint32 offset, std::span<const uint8> bytes) {
		ResultStatus status = ReadSector(sectorIndex);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::copy_n(bytes.begin(), FatInternal::EntryBytes, sector.begin() + static_cast<std::ptrdiff_t>(offset));
		return WriteSector(sectorIndex);
	}


	ResultStatus WriteEntryAt(uint32 sectorIndex, uint32 offset, const FatInternal::DirEntry& entry) {
		std::array<uint8, FatInternal::EntryBytes> bytes{};
		FatInternal::StoreEntry(std::span<uint8>(bytes), entry);
		return WriteEntryBytesAt(sectorIndex, offset, bytes);
	}


	ResultStatus MarkDeletedAt(uint32 sectorIndex, uint32 offset) {
		ResultStatus status = ReadSector(sectorIndex);
		if (status != ResultStatus::ok) {
			return status;
		}

		sector[offset] = 0xE5;
		return WriteSector(sectorIndex);
	}


	uint32 FindFreeFileSlot() const {
		for (uint32 index = 0; index < MaxOpenFiles; index++) {
			if (!files[index].active) {
				return index;
			}
		}

		return MaxOpenFiles;
	}


	// The first cluster of a directory entry that the module uses. FAT12 and FAT16 hold the cluster in the low word alone; the
	// high word of an entry on those volumes is not a cluster number.
	uint32 EntryCluster(const FatInternal::DirEntry& entry) const {
		return layout.IsFat32() ? entry.FirstCluster() : entry.firstClusterLow;
	}


	// A file's first cluster: zero for an empty file, and a cluster of the volume for a file with data. Anything else is
	// corruption, and no write may follow it.
	ResultStatus CheckFileCluster(uint32 firstCluster, uint32 size) const {
		if (size == 0) {
			return firstCluster == 0 ? ResultStatus::ok : ResultStatus::invalidData;
		}

		return firstCluster >= 2 && firstCluster <= layout.MaxCluster() ? ResultStatus::ok : ResultStatus::invalidData;
	}


	bool FileEntryOpen(uint32 sector, uint32 offset) const {
		for (uint32 index = 0; index < MaxOpenFiles; index++) {
			if (files[index].active && files[index].entrySector == sector && files[index].entryOffset == offset) {
				return true;
			}
		}

		return false;
	}


	bool FileChainOpen(uint32 firstCluster) const {
		if (firstCluster < 2) {
			return false;
		}

		for (uint32 index = 0; index < MaxOpenFiles; index++) {
			if (files[index].active && files[index].firstCluster == firstCluster) {
				return true;
			}
		}

		return false;
	}


	bool DirectoryOpen(uint32 cluster) const {
		for (uint32 index = 0; index < MaxOpenDirectories; index++) {
			if (directories[index].active && !directories[index].fixedRoot && directories[index].cluster == cluster) {
				return true;
			}
		}

		return false;
	}


	// An open file whose directory entry lives in the given directory's chain. Removing or renaming that directory would
	// delete or move the entry under the open handle.
	bool DirectoryHasOpenFile(uint32 cluster) {
		uint32 current = cluster;
		uint32 guard = 0;
		while (current >= 2 && current <= layout.MaxCluster()) {
			for (uint32 sector = 0; sector < layout.sectorsPerCluster; sector++) {
				uint32 dataSector = layout.DataSector(current, sector);
				for (uint32 index = 0; index < MaxOpenFiles; index++) {
					if (files[index].active && files[index].entrySector == dataSector) {
						return true;
					}
				}
			}

			uint32 next = 0;
			if (FatNext(current, next) != ResultStatus::ok) {
				return false;
			}

			current = next;
			guard++;
			if (guard > layout.clusterCount) {
				return false;
			}
		}

		return false;
	}


	ResultStatus ClusterAt(uint32 first, uint32 index, uint32& cluster) {
		if (first < 2) {
			return ResultStatus::notFound;
		}

		if (first > layout.MaxCluster()) {
			return ResultStatus::invalidData;
		}

		uint32 current = first;
		for (uint32 step = 0; step < index; step++) {
			uint32 next = 0;
			ResultStatus status = FatNext(current, next);
			if (status == ResultStatus::notFound) {
				return ResultStatus::notFound;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			current = next;
			if (step > layout.clusterCount) {
				return ResultStatus::invalidData;
			}
		}

		cluster = current;
		return ResultStatus::ok;
	}


	ResultStatus WriteClusterPart(uint32 cluster, uint32 offsetInCluster, std::span<const uint8> data) {
		std::size_t done = 0;
		while (done < data.size()) {
			uint32 offset = offsetInCluster + static_cast<uint32>(done);
			uint32 sectorInCluster = offset >> sectorShift;
			uint32 inSector = offset & (layout.bytesPerSector - 1);
			std::size_t chunk = std::min<std::size_t>(data.size() - done, layout.bytesPerSector - inSector);
			ResultStatus status = ReadSector(layout.DataSector(cluster, sectorInCluster));
			if (status != ResultStatus::ok) {
				return status;
			}

			std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(done), chunk, sector.begin() + static_cast<std::ptrdiff_t>(inSector));
			status = WriteSector(layout.DataSector(cluster, sectorInCluster));
			if (status != ResultStatus::ok) {
				return status;
			}

			done += chunk;
		}

		return ResultStatus::ok;
	}


	ResultStatus UpdateFileEntry(const FileSlot& file) {
		ResultStatus status = ReadSector(file.entrySector);
		if (status != ResultStatus::ok) {
			return status;
		}

		FatInternal::DirEntry entry = FatInternal::ParseEntry(std::span<const uint8>(sector.data() + file.entryOffset, FatInternal::EntryBytes));
		entry.firstClusterHigh = static_cast<uint16>(file.firstCluster >> 16);
		entry.firstClusterLow = static_cast<uint16>(file.firstCluster & 0xFFFF);
		entry.size = static_cast<uint32>(file.size);
		FatInternal::StoreEntry(std::span<uint8>(sector.data() + file.entryOffset, FatInternal::EntryBytes), entry);
		return WriteSector(file.entrySector);
	}


	ResultStatus WriteRaw(FileSlot& file, uint64 position, std::span<const uint8> data) {
		std::size_t done = 0;
		while (done < data.size()) {
			uint32 index = static_cast<uint32>((position + done) >> clusterShift);
			uint32 inCluster = static_cast<uint32>((position + done) & (layout.ClusterBytes() - 1));
			std::size_t chunk = std::min<std::size_t>(data.size() - done, layout.ClusterBytes() - inCluster);
			uint32 cluster = 0;
			ResultStatus status = ClusterAt(file.firstCluster, index, cluster);
			if (status == ResultStatus::notFound) {
				status = AllocateCluster(cluster);
				if (status != ResultStatus::ok) {
					return status;
				}

				status = ZeroCluster(cluster);
				if (status != ResultStatus::ok) {
					return status;
				}

				if (file.firstCluster < 2) {
					file.firstCluster = cluster;
				} else {
					uint32 previous = 0;
					status = ClusterAt(file.firstCluster, index - 1, previous);
					if (status == ResultStatus::notFound) {
						return ResultStatus::invalidData;
					}

					if (status != ResultStatus::ok) {
						return status;
					}

					status = FatSet(previous, cluster);
					if (status != ResultStatus::ok) {
						return status;
					}
				}
			} else if (status != ResultStatus::ok) {
				return status;
			}

			status = WriteClusterPart(cluster, inCluster, data.subspan(done, chunk));
			if (status != ResultStatus::ok) {
				return status;
			}

			done += chunk;
		}

		return ResultStatus::ok;
	}


	ResultStatus WriteData(FileSlot& file, std::span<const uint8> data, std::size_t& bytesWritten) {
		bytesWritten = 0;
		if (data.empty()) {
			return ResultStatus::ok;
		}

		uint32 oldFirst = file.firstCluster;
		uint64 oldSize = file.size;
		uint64 position = file.position;
		if (position + data.size() > 0xFFFFFFFFull) {
			return ResultStatus::fileTooLarge;
		}

		if (position > file.size) {
			std::array<uint8, 512> zeros{};
			uint64 gap = position - file.size;
			uint64 at = file.size;
			while (gap > 0) {
				std::size_t chunk = static_cast<std::size_t>(std::min<uint64>(gap, zeros.size()));
				ResultStatus status = WriteRaw(file, at, std::span<const uint8>(zeros.data(), chunk));
				if (status != ResultStatus::ok) {
					file.firstCluster = oldFirst;
					return status;
				}

				at += chunk;
				gap -= chunk;
			}
		}

		ResultStatus status = WriteRaw(file, position, data);
		if (status != ResultStatus::ok) {
			file.firstCluster = oldFirst;
			file.size = oldSize;
			return status;
		}

		file.size = std::max<uint64>(file.size, position + data.size());
		status = UpdateFileEntry(file);
		if (status != ResultStatus::ok) {
			file.firstCluster = oldFirst;
			file.size = oldSize;
			return status;
		}

		file.position = position + data.size();
		bytesWritten = data.size();
		return ResultStatus::ok;
	}


	ResultStatus TruncateFile(FileSlot& file) {
		uint32 oldFirst = file.firstCluster;
		uint64 oldSize = file.size;
		file.firstCluster = 0;
		file.size = 0;
		file.position = 0;
		file.cluster = 0;
		file.clusterIndex = 0;
		ResultStatus status = UpdateFileEntry(file);
		if (status != ResultStatus::ok) {
			file.firstCluster = oldFirst;
			file.size = oldSize;
			return status;
		}

		if (oldFirst >= 2) {
			status = FreeChain(oldFirst);
		}

		return status;
	}


	// The parent directory and the last component of a path that names an entry to create or rename.
	ResultStatus ResolveParent(std::string_view path, DirRef& parent, std::string_view& leaf) {
		std::string_view rest = path;
		while (!rest.empty() && rest.front() == '/') {
			rest.remove_prefix(1);
		}

		while (!rest.empty() && rest.back() == '/') {
			rest.remove_suffix(1);
		}

		if (rest.empty()) {
			return ResultStatus::invalidParameter;
		}

		std::size_t slash = rest.rfind('/');
		leaf = slash == std::string_view::npos ? rest : std::string_view(rest.data() + slash + 1, rest.size() - slash - 1);
		if (leaf.empty() || leaf == "." || leaf == "..") {
			return ResultStatus::invalidParameter;
		}

		if (slash == std::string_view::npos) {
			parent = Root();
			return ResultStatus::ok;
		}

		std::string_view parentPath(rest.data(), slash);
		while (!parentPath.empty() && parentPath.back() == '/') {
			parentPath.remove_suffix(1);
		}

		if (parentPath.empty()) {
			parent = Root();
			return ResultStatus::ok;
		}

		ResolvedEntry resolved;
		ResultStatus status = Resolve(parentPath, resolved);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (resolved.root) {
			parent = Root();
			return ResultStatus::ok;
		}

		if (!resolved.entry.IsDirectory()) {
			return ResultStatus::notDirectory;
		}

		uint32 cluster = EntryCluster(resolved.entry);
		if (cluster < 2 || cluster > layout.MaxCluster()) {
			return ResultStatus::invalidData;
		}

		parent.fixedRoot = false;
		parent.cluster = cluster;
		return ResultStatus::ok;
	}


	static char UpperAscii(char value) {
		return value >= 'a' && value <= 'z' ? static_cast<char>(value - 'a' + 'A') : value;
	}


	static bool IsShortNameChar(char value) {
		if ((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') || (value >= '0' && value <= '9')) {
			return true;
		}

		for (char allowed : std::string_view("!#$%&'()-@^_`{}~")) {
			if (value == allowed) {
				return true;
			}
		}

		return false;
	}


	bool ShortNameExists(DirRef directory, const std::array<uint8, 11>& shortName) {
		DirCursor cursor = StartCursor(directory);
		while (true) {
			FatInternal::DirEntry entry;
			uint32 sectorIndex = 0;
			uint32 entryOffset = 0;
			ResultStatus status = NextEntry(cursor, entry, sectorIndex, entryOffset);
			if (status == ResultStatus::notFound) {
				return false;
			}

			if (status != ResultStatus::ok) {
				return false;
			}

			if (entry.IsEnd()) {
				return false;
			}

			if (entry.IsDeleted() || entry.IsLongName() || entry.IsVolumeLabel()) {
				continue;
			}

			bool equal = true;
			for (uint32 index = 0; index < 11; index++) {
				if (FatInternal::FoldAscii(static_cast<char>(entry.name[index])) != FatInternal::FoldAscii(static_cast<char>(shortName[index]))) {
					equal = false;
					break;
				}
			}

			if (equal) {
				return true;
			}
		}
	}


	// True when name is a uniform-case 8.3 name that the short entry can hold as it is.
	bool MakeShortName(std::string_view name, std::array<uint8, 11>& shortName, uint8& caseFlags) {
		std::size_t dot = name.rfind('.');
		std::string_view base = dot == std::string_view::npos ? name : std::string_view(name.data(), dot);
		std::string_view extension = dot == std::string_view::npos ? std::string_view() : std::string_view(name.data() + dot + 1, name.size() - dot - 1);
		if (dot != std::string_view::npos && name.find('.') != dot) {
			return false;
		}

		if (base.empty() || base.size() > 8 || extension.size() > 3) {
			return false;
		}

		bool upperBase = false;
		bool lowerBase = false;
		bool upperExtension = false;
		bool lowerExtension = false;
		for (char value : base) {
			if (!IsShortNameChar(value)) {
				return false;
			}

			upperBase = upperBase || (value >= 'A' && value <= 'Z');
			lowerBase = lowerBase || (value >= 'a' && value <= 'z');
		}

		for (char value : extension) {
			if (!IsShortNameChar(value)) {
				return false;
			}

			upperExtension = upperExtension || (value >= 'A' && value <= 'Z');
			lowerExtension = lowerExtension || (value >= 'a' && value <= 'z');
		}

		if ((upperBase && lowerBase) || (upperExtension && lowerExtension)) {
			return false;
		}

		shortName.fill(' ');
		for (std::size_t index = 0; index < base.size(); index++) {
			shortName[index] = static_cast<uint8>(UpperAscii(base[index]));
		}

		for (std::size_t index = 0; index < extension.size(); index++) {
			shortName[8 + index] = static_cast<uint8>(UpperAscii(extension[index]));
		}

		caseFlags = 0;
		if (lowerBase) {
			caseFlags = static_cast<uint8>(caseFlags | 0x08);
		}

		if (lowerExtension) {
			caseFlags = static_cast<uint8>(caseFlags | 0x10);
		}

		return true;
	}


	// An alias for a long name: up to six source characters, a tilde and a number, then the extension. The first alias that
	// the directory does not use wins.
	bool MakeAlias(std::string_view name, DirRef directory, std::array<uint8, 11>& shortName) {
		std::size_t dot = name.rfind('.');
		std::string_view base = dot == std::string_view::npos ? name : std::string_view(name.data(), dot);
		std::string_view extension = dot == std::string_view::npos ? std::string_view() : std::string_view(name.data() + dot + 1, name.size() - dot - 1);

		std::array<char, 6> cleanBase{};
		uint32 baseLength = 0;
		for (char value : base) {
			if (baseLength == cleanBase.size()) {
				break;
			}

			if (IsShortNameChar(value)) {
				cleanBase[baseLength++] = UpperAscii(value);
			}
		}

		if (baseLength == 0) {
			cleanBase = {'F', 'I', 'L', 'E', 0, 0};
			baseLength = 4;
		}

		std::array<char, 3> cleanExtension{};
		uint32 extensionLength = 0;
		for (char value : extension) {
			if (extensionLength == cleanExtension.size()) {
				break;
			}

			if (IsShortNameChar(value)) {
				cleanExtension[extensionLength++] = UpperAscii(value);
			}
		}

		for (uint32 number = 1; number <= 999999; number++) {
			std::array<char, 8> suffix{};
			uint32 suffixLength = 0;
			suffix[suffixLength++] = '~';
			std::array<char, 8> digits{};
			uint32 digitCount = 0;
			uint32 remainder = number;
			while (remainder > 0 && digitCount < digits.size()) {
				digits[digitCount++] = static_cast<char>('0' + remainder % 10);
				remainder /= 10;
			}

			for (uint32 index = digitCount; index > 0; index--) {
				suffix[suffixLength++] = digits[index - 1];
			}

			uint32 keep = std::min<uint32>(baseLength, 8 - suffixLength);
			shortName.fill(' ');
			for (uint32 index = 0; index < keep; index++) {
				shortName[index] = static_cast<uint8>(cleanBase[index]);
			}

			for (uint32 index = 0; index < suffixLength; index++) {
				shortName[keep + index] = static_cast<uint8>(suffix[index]);
			}

			for (uint32 index = 0; index < extensionLength; index++) {
				shortName[8 + index] = static_cast<uint8>(cleanExtension[index]);
			}

			if (!ShortNameExists(directory, shortName)) {
				return true;
			}
		}

		return false;
	}


	using NameSlot = std::array<uint8, 32>;


	// The 32-byte slots of a new entry: the long-name entries, then the short entry. slotCount is 1 for a short name.
	ResultStatus BuildNameEntries(std::string_view name, DirRef directory, uint8 attributes, uint32 firstCluster, uint32 size, std::array<NameSlot, FatInternal::MaxLongNameEntries + 1>& slots, uint32& slotCount) {
		std::array<uint8, 11> shortName{};
		uint8 caseFlags = 0;
		bool needsLongName = !MakeShortName(name, shortName, caseFlags);
		if (needsLongName) {
			std::array<uint16, FatInternal::MaxLongNameUnits> units{};
			uint32 unitCount = 0;
			ResultStatus unitStatus = FatInternal::Utf8ToUtf16(name, std::span<uint16>(units), unitCount);
			if (unitStatus != ResultStatus::ok) {
				return unitStatus;
			}

			if (unitCount == 0 || unitCount > FatInternal::MaxLongNameUnits) {
				return ResultStatus::fileNameTooLong;
			}

			if (!MakeAlias(name, directory, shortName)) {
				return ResultStatus::fileExists;
			}

			uint8 checksum = FatInternal::LongNameChecksum(shortName);
			uint32 longCount = (unitCount + 12) / 13;
			for (uint32 sequence = longCount; sequence >= 1; sequence--) {
				FatInternal::LongNameEntry entry;
				entry.sequence = static_cast<uint8>(sequence | (sequence == longCount ? 0x40 : 0x00));
				entry.checksum = checksum;
				entry.characters.fill(0xFFFF);
				for (uint32 index = 0; index < 13; index++) {
					uint32 unitIndex = (sequence - 1) * 13 + index;
					entry.characters[index] = unitIndex < unitCount ? units[unitIndex] : static_cast<uint16>(unitIndex == unitCount ? 0x0000 : 0xFFFF);
				}

				FatInternal::StoreLongName(std::span<uint8>(slots[longCount - sequence]), entry);
			}

			slotCount = longCount;
		} else {
			slotCount = 0;
		}

		FatInternal::DirEntry entry;
		entry.name = shortName;
		entry.caseFlags = caseFlags;
		entry.attributes = attributes;
		entry.writeDate = FatInternal::DefaultWriteDate;
		entry.writeTime = FatInternal::DefaultWriteTime;
		entry.firstClusterHigh = static_cast<uint16>(firstCluster >> 16);
		entry.firstClusterLow = static_cast<uint16>(firstCluster & 0xFFFF);
		entry.size = size;
		FatInternal::StoreEntry(std::span<uint8>(slots[slotCount]), entry);
		slotCount++;
		return ResultStatus::ok;
	}


	struct SlotRun {
		DirCursor cursor;
		uint32 count = 0;
	};


	// The first run of count free slots of a directory. A deleted entry is a free slot; an end entry makes the rest of the
	// directory free, and a cluster directory grows by one cluster at a time while the run is too short.
	ResultStatus FindSlotRun(DirRef directory, uint32 needed, SlotRun& run) {
		DirCursor cursor = StartCursor(directory);
		DirCursor start = cursor;
		uint32 runLength = 0;
		while (true) {
			DirCursor current = cursor;
			FatInternal::DirEntry entry;
			uint32 sectorIndex = 0;
			uint32 entryOffset = 0;
			ResultStatus status = NextEntry(cursor, entry, sectorIndex, entryOffset);
			if (status == ResultStatus::notFound) {
				if (directory.fixedRoot) {
					return ResultStatus::noSpaceLeftOnDevice;
				}

				uint32 cluster = 0;
				status = AllocateCluster(cluster);
				if (status != ResultStatus::ok) {
					return status;
				}

				status = ZeroCluster(cluster);
				if (status != ResultStatus::ok) {
					return status;
				}

				status = FatSet(current.cluster, cluster);
				if (status != ResultStatus::ok) {
					return status;
				}

				cursor = current;
				cursor.cluster = cluster;
				cursor.clusterIndex++;
				cursor.offset = 0;
				cursor.end = false;
				uint32 slots = layout.ClusterBytes() / FatInternal::EntryBytes;
				if (runLength == 0) {
					start = cursor;
				}

				if (runLength + slots >= needed) {
					run.cursor = start;
					run.count = needed;
					return ResultStatus::ok;
				}

				runLength += slots;
				// The slots of the new cluster are counted; the next entry is the end of the cluster, so a further
				// extension follows when the run is still too short.
				cursor.offset = layout.ClusterBytes();
				continue;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			bool free = entry.IsDeleted() || entry.IsEnd();
			if (free) {
				if (runLength == 0) {
					start = current;
				}

				runLength++;
				if (runLength >= needed) {
					run.cursor = start;
					run.count = needed;
					return ResultStatus::ok;
				}
			} else {
				runLength = 0;
			}
		}
	}


	ResultStatus WriteSlots(DirRef directory, const std::array<NameSlot, FatInternal::MaxLongNameEntries + 1>& slots, uint32 slotCount, uint32& shortSector, uint32& shortOffset) {
		SlotRun run;
		ResultStatus status = FindSlotRun(directory, slotCount, run);
		if (status != ResultStatus::ok) {
			return status;
		}

		DirCursor cursor = run.cursor;
		for (uint32 index = 0; index < slotCount; index++) {
			FatInternal::DirEntry entry;
			uint32 sectorIndex = 0;
			uint32 entryOffset = 0;
			status = NextEntry(cursor, entry, sectorIndex, entryOffset);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = WriteEntryBytesAt(sectorIndex, entryOffset, slots[index]);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (index + 1 == slotCount) {
				shortSector = sectorIndex;
				shortOffset = entryOffset;
			}
		}

		return ResultStatus::ok;
	}


	ResultStatus DeleteEntrySet(const ResolvedEntry& resolved) {
		ResultStatus status = MarkDeletedAt(resolved.sector, resolved.offset);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (resolved.setCount <= 1) {
			return ResultStatus::ok;
		}

		status = MarkDeletedAt(resolved.setSector, resolved.setOffset);
		if (status != ResultStatus::ok) {
			return status;
		}

		DirCursor cursor = StartCursor(resolved.parent);
		while (true) {
			FatInternal::DirEntry entry;
			uint32 sectorIndex = 0;
			uint32 entryOffset = 0;
			status = NextEntry(cursor, entry, sectorIndex, entryOffset);
			if (status != ResultStatus::ok) {
				return status == ResultStatus::notFound ? ResultStatus::invalidData : status;
			}

			if (sectorIndex == resolved.setSector && entryOffset == resolved.setOffset) {
				for (uint32 index = 1; index < resolved.setCount; index++) {
					status = NextEntry(cursor, entry, sectorIndex, entryOffset);
					if (status != ResultStatus::ok) {
						return status;
					}

					status = MarkDeletedAt(sectorIndex, entryOffset);
					if (status != ResultStatus::ok) {
						return status;
					}
				}

				return ResultStatus::ok;
			}
		}
	}


	ResultStatus DirectoryIsEmpty(uint32 cluster) {
		DirRef directory;
		directory.fixedRoot = false;
		directory.cluster = cluster;
		DirCursor cursor = StartCursor(directory);
		while (true) {
			FatInternal::DirEntry entry;
			uint32 sectorIndex = 0;
			uint32 entryOffset = 0;
			ResultStatus status = NextEntry(cursor, entry, sectorIndex, entryOffset);
			if (status == ResultStatus::notFound) {
				return ResultStatus::ok;
			}

			if (status != ResultStatus::ok) {
				return status;
			}

			if (entry.IsEnd()) {
				return ResultStatus::ok;
			}

			if (entry.IsDeleted() || entry.IsLongName() || entry.IsVolumeLabel() || entry.IsDot() || entry.IsDotDot()) {
				continue;
			}

			return ResultStatus::directoryNotEmpty;
		}
	}


	ResultStatus CreateFile(std::string_view path, OpenMode mode, FileHandle& handle) {
		DirRef parent;
		std::string_view leaf;
		ResultStatus status = ResolveParent(path, parent, leaf);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (leaf.size() > MaxNameBytes) {
			return ResultStatus::fileNameTooLong;
		}

		std::array<NameSlot, FatInternal::MaxLongNameEntries + 1> slots{};
		uint32 slotCount = 0;
		status = BuildNameEntries(leaf, parent, FatInternal::AttrArchive, 0, 0, slots, slotCount);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 shortSector = 0;
		uint32 shortOffset = 0;
		status = WriteSlots(parent, slots, slotCount, shortSector, shortOffset);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 slot = FindFreeFileSlot();
		if (slot == MaxOpenFiles) {
			return ResultStatus::tooManyOpenFiles;
		}

		FileSlot& file = files[slot];
		file = FileSlot{};
		file.active = true;
		file.generation = AllocateGeneration();
		file.readable = HasMode(mode, OpenMode::read);
		file.writable = HasMode(mode, OpenMode::write) || HasMode(mode, OpenMode::append) || HasMode(mode, OpenMode::truncate);
		file.append = HasMode(mode, OpenMode::append);
		file.entrySector = shortSector;
		file.entryOffset = shortOffset;
		handle.index = static_cast<uint16>(slot);
		handle.generation = file.generation;
		return ResultStatus::ok;
	}


	ResultStatus FatGet(uint32 cluster, uint32& value) {
		if (cluster < 2 || cluster > layout.MaxCluster()) {
			return ResultStatus::outOfRange;
		}

		uint32 sectorInFat = 0;
		uint32 inSector = 0;
		FatEntryPosition(cluster, sectorInFat, inSector);
		if (layout.type == FileSystemType::fat12) {
			uint8 raw[2] = {};
			ResultStatus status = ReadFatEntryBytes(sectorInFat, inSector, raw);
			if (status != ResultStatus::ok) {
				return status;
			}

			uint16 pair = static_cast<uint16>(raw[0] | (static_cast<uint16>(raw[1]) << 8));
			value = (cluster & 1) != 0 ? (pair >> 4) : (pair & 0x0FFF);
		} else if (layout.type == FileSystemType::fat16) {
			uint8 raw[2] = {};
			ResultStatus status = ReadFatEntryBytes(sectorInFat, inSector, raw);
			if (status != ResultStatus::ok) {
				return status;
			}

			value = static_cast<uint16>(raw[0] | (static_cast<uint16>(raw[1]) << 8));
		} else {
			uint8 raw[4] = {};
			ResultStatus status = ReadFatEntryBytes(sectorInFat, inSector, raw);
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


	// Reads the whole sectors at the start of out, from the file's position, which is a sector boundary in file.cluster. The
	// sectors go to out itself, one device read for each run that is contiguous on the medium: a run goes on into the next
	// cluster only when the FAT chain gives cluster + 1. The sector buffer is not used, so it keeps no bytes of the run. On
	// success the file's cluster and cluster index move to the last cluster the run reached, and runBytes is the bytes read.
	ResultStatus ReadRun(FileSlot& file, std::span<uint8> out, std::size_t& runBytes) {
		runBytes = 0;
		uint32 wanted = static_cast<uint32>(out.size() >> sectorShift);
		uint32 sectorInCluster = static_cast<uint32>(file.position & (layout.ClusterBytes() - 1)) >> sectorShift;
		uint32 firstSector = layout.DataSector(file.cluster, sectorInCluster);
		uint32 cluster = file.cluster;
		uint32 sectors = 0;
		while (true) {
			uint32 here = std::min<uint32>(wanted - sectors, layout.sectorsPerCluster - sectorInCluster);
			sectors += here;
			if (sectors == wanted) {
				break;
			}

			uint32 next = 0;
			if (FatNext(cluster, next) != ResultStatus::ok || next != cluster + 1) {
				break;
			}

			cluster = next;
			sectorInCluster = 0;
		}

		runBytes = static_cast<std::size_t>(sectors) << sectorShift;
		ResultStatus status = device->Read(firstSector << blockShift, out.first(runBytes));
		if (status != ResultStatus::ok) {
			runBytes = 0;
			return status;
		}

		file.cluster = cluster;
		file.clusterIndex = static_cast<uint32>((file.position + runBytes - 1) >> clusterShift);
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

			sectorIndex = layout.RootSector() + (cursor.offset >> sectorShift);
			entryOffset = cursor.offset & (layout.bytesPerSector - 1);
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

			sectorIndex = layout.DataSector(cursor.cluster, cursor.offset >> sectorShift);
			entryOffset = cursor.offset & (layout.bytesPerSector - 1);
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

		if (!state.active || last) {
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
		bool setStarted = false;
		uint32 setSector = 0;
		uint32 setOffset = 0;
		uint32 setCount = 0;
		entrySetCount = 0;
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
				setStarted = false;
				setCount = 0;
				continue;
			}

			if (entry.IsLongName()) {
				if (!setStarted) {
					setStarted = true;
					setSector = sectorIndex;
					setOffset = entryOffset;
					setCount = 1;
				} else {
					setCount++;
				}

				FatInternal::LongNameEntry longEntry = FatInternal::ParseLongName(std::span<const uint8>(sector.data() + entryOffset, FatInternal::EntryBytes));
				AddLongName(lfn, longEntry);
				continue;
			}

			if (entry.IsVolumeLabel()) {
				ResetLfn(lfn);
				setStarted = false;
				setCount = 0;
				continue;
			}

			if (!setStarted) {
				setStarted = true;
				setSector = sectorIndex;
				setOffset = entryOffset;
				setCount = 1;
			} else {
				setCount++;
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
				setStarted = false;
				setCount = 0;
				continue;
			}

			entrySetSector = setSector;
			entrySetOffset = setOffset;
			entrySetCount = setCount;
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
				resolved.setSector = entrySetSector;
				resolved.setOffset = entrySetOffset;
				resolved.setCount = entrySetCount;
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
			std::string_view component = last ? rest : std::string_view(rest.data(), slash);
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

			uint32 foundCluster = EntryCluster(found.entry);
			if (foundCluster < 2 || foundCluster > layout.MaxCluster()) {
				return ResultStatus::invalidData;
			}

			current.fixedRoot = false;
			current.cluster = foundCluster;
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

		uint32 cluster = EntryCluster(resolved.entry);
		if (cluster < 2 || cluster > layout.MaxCluster()) {
			return ResultStatus::invalidData;
		}

		directory.fixedRoot = false;
		directory.cluster = cluster;
		return ResultStatus::ok;
	}
};
