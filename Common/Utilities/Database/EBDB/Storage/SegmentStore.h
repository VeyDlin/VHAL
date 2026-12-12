#pragma once
#include <Utilities/Database/EBDB/Storage/FileAccess.h>
#include <Utilities/Database/EBDB/Storage/FileNames.h>
#include <Utilities/Database/EBDB/Storage/Format.h>
#include <Utilities/Database/EBDB/Storage/SegmentScan.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


// Append-only segment store with copy-on-write pages, commit records and recovery (design section 9 of the EBDB design). One writer at
// a time. The caller supplies the file system and one arena for every buffer the store needs. The store only appends to its segment
// files, syncs after each commit, and deletes nothing, so it relies on the file system contract of IFileSystem and no more.


namespace EBDB {


// Where each buffer sits in the arena. RequiredArenaBytes and the constructor both use this layout, so the size the caller provides is
// always the end of the last buffer.
struct SegmentStoreArenaLayout {
	std::size_t pageOffset = 0;
	std::size_t pageBytes = 0;
	std::size_t recordOffset = 0;
	std::size_t recordBytes = 0;
	std::size_t rootOffset = 0;
	std::size_t rootBytes = 0;
	std::size_t totalBytes = 0;
};


// What one slot of a segment holds, as the cleaner sees it.
enum class SlotKind : uint8 {
	page,
	record,
	empty,
};


// The result of looking at a slot. A page carries its header, a commit record carries the slots it spans.
struct SlotInspection {
	SlotKind kind = SlotKind::empty;
	PageInfo info {};
	std::size_t recordSlots = 0;
};


// Append-only segment store. Created in a directory of the file system, recovered from it, and committed to one commit at a time.
class SegmentStore {
private:
	IFileSystem* fileSystem = nullptr;
	std::array<char, Storage::MaximumDirectoryBytes> directory {};
	std::size_t directoryLength = 0;
	SegmentStoreConfig config {};
	std::span<uint8> pageBuffer {};
	std::span<uint8> recordBuffer {};
	std::span<uint8> rootBuffer {};
	uint64 storeIdentity = 0;
	uint64 anchorSequence = 0;
	uint64 oldestSegmentSequence = 0;
	uint64 currentSegmentSequence = 0;
	uint32 nextFreeSlot = 0;
	FileHandle writerHandle {};
	bool writerOpen = false;
	bool usable = true;
	uint64 lastCommitSequence = 0;
	uint32 lastCommitChecksum = 0;
	std::size_t rootPayloadLength = 0;
	// Where recovery starts, as the newest valid anchor records it. No segment before it is scanned, so one before it may be retired.
	uint64 newestAnchorStart = 0;


public:
	// Creates an empty store in the directory. The identity is recorded in every file and seeds the commit chain, so a file left
	// behind by an earlier store is never taken for part of this one. Fails with fileExists when either anchor file exists.
	static inline Result<SegmentStore> Create(
		IFileSystem& fileSystem,
		std::string_view directory,
		const SegmentStoreConfig& config,
		uint64 storeIdentity,
		std::span<uint8> arena);

	// Recovers an existing store. Adopts the last commit of the unbroken chain and starts a fresh segment for new commits.
	static inline Result<SegmentStore> Open(
		IFileSystem& fileSystem,
		std::string_view directory,
		const SegmentStoreConfig& config,
		std::span<uint8> arena);

	// Arena bytes the store needs for a configuration. A smaller arena makes Create and Open fail with outOfMemory.
	static inline std::size_t RequiredArenaBytes(const SegmentStoreConfig& config);

	// Appends the pages, then a commit record, then syncs. Returns when the record is durable. A commit never spans two segments: when
	// it does not fit the rest of the current one, that segment is closed and the commit starts the next. A commit that could not fit
	// an empty segment fails with transactionTooLarge.
	inline Result<CommitReceipt> Commit(std::span<const PageInput> pages, std::span<const uint8> rootPayload);

	// Address the first page of a commit with this many pages and root payload would get if it were made now.
	inline Result<PageAddress> PredictFirstPageAddress(std::size_t pageCount, std::size_t rootPayloadBytes) const;

	// Copies the payload of the page at address into payloadOut and returns its length. Fails with dataCorrupted when the page does not
	// verify.
	inline Result<std::size_t> ReadPage(PageAddress address, std::span<uint8> payloadOut);

	// Like ReadPage, and also returns what the page header records: its level, object, and the commit that wrote it.
	inline Result<PageInfo> ReadPageWithInfo(PageAddress address, std::span<uint8> payloadOut);

	// Looks at one slot the way the cleaner walks a closed segment: a page that verifies (its payload is copied out), the first slot of a
	// commit record (with the slots the record spans), or a slot that holds nothing recovery reads. A page-type slot that does not verify
	// fails with dataCorrupted.
	inline Result<SlotInspection> InspectSlot(PageAddress address, std::span<uint8> payloadOut);

	// Writes an anchor that makes the next recovery start at the current segment.
	inline ResultStatus Checkpoint();

	// Deletes a segment file. The caller guarantees that recovery never scans it and that no commit still reads it. The open segment cannot
	// be deleted. A file that is already gone is not an error.
	inline ResultStatus RemoveSegment(uint64 segmentSequence);

	// Syncs and closes the open segment. The store refuses commits afterwards.
	inline ResultStatus Close();

	inline uint64 LastCommitSequence() const;

	inline uint64 CurrentSegmentSequence() const;

	// Slots of one segment that hold pages or commit records; the header page is not one of them.
	inline uint32 SlotCount() const;

	// The segment where recovery starts, as the newest valid anchor records it.
	inline uint64 NewestAnchorStartSequence() const;

	// The oldest segment file that may still exist, as the newest valid anchor records it. Recovery removes the files that are not
	// in the usage table from this segment on.
	inline uint64 OldestSegmentSequence() const;

	// Records the oldest segment file that may exist before the next checkpoint's retirement. The next anchor carries it.
	inline void SetOldestSegmentSequence(uint64 segmentSequence);

	// Root payload of the last commit, valid until the next commit.
	inline std::span<const uint8> RootPayload() const;


private:
	inline SegmentStore(
		IFileSystem& fileSystemReference,
		std::string_view directoryPath,
		const SegmentStoreConfig& configuration,
		std::span<uint8> arena);

	static inline ResultStatus ValidateConfig(const SegmentStoreConfig& config);

	static inline SegmentStoreArenaLayout LayoutOf(const SegmentStoreConfig& config);

	inline std::string_view DirectoryText() const;

	inline uint32 SlotsPerSegment() const;

	inline ResultStatus StartSegment(uint64 segmentSequence);

	inline ResultStatus RollSegment();

	inline Result<uint32> AppendCommit(
		std::span<const PageInput> pages,
		std::span<const uint8> rootPayload,
		uint64 commitSequence,
		std::size_t recordLength,
		std::size_t recordSlots);
};


inline SegmentStoreArenaLayout SegmentStore::LayoutOf(const SegmentStoreConfig& configuration) {
	SegmentStoreArenaLayout layout;
	layout.pageBytes = configuration.pageSize;
	layout.recordOffset = layout.pageOffset + layout.pageBytes;
	// A record holds at most one checksum per slot of the segment, plus the largest root payload.
	const uint32 slotsPerSegment = configuration.segmentSize / configuration.pageSize - 1;
	layout.recordBytes = Storage::CommitRecordRootOffset(slotsPerSegment) + maximumRootPayloadBytes;
	layout.rootOffset = layout.recordOffset + layout.recordBytes;
	layout.rootBytes = maximumRootPayloadBytes;
	layout.totalBytes = layout.rootOffset + layout.rootBytes;
	return layout;
}


inline Result<SegmentStore> SegmentStore::Create(
	IFileSystem& fileSystem,
	std::string_view directory,
	const SegmentStoreConfig& config,
	uint64 storeIdentity,
	std::span<uint8> arena)
{
	ResultStatus valid = ValidateConfig(config);
	if (valid != ResultStatus::ok) {
		return valid;
	}
	if (directory.size() > Storage::MaximumDirectoryBytes) {
		return ResultStatus::invalidArgument;
	}
	if (arena.size() < RequiredArenaBytes(config)) {
		return ResultStatus::outOfMemory;
	}

	// Creating over an existing store would silently replace its anchors, so any anchor file is refused.
	for (std::size_t index = 0; index < 2; index++) {
		const Storage::FileName name = Storage::AnchorFileName(index);
		const Storage::StorePath path = Storage::JoinPath(directory, name.Text());
		Result<bool> exists = Storage::PathExists(fileSystem, path.Text());
		if (!exists) {
			return exists.Error();
		}
		if (*exists) {
			return ResultStatus::fileExists;
		}
	}

	SegmentStore store(fileSystem, directory, config, arena);
	store.storeIdentity = storeIdentity;
	store.lastCommitChecksum = Storage::GenesisChecksum(storeIdentity);
	// The segment exists before the anchor that names it, so an anchor never points at a missing segment.
	ResultStatus started = store.StartSegment(0);
	if (started != ResultStatus::ok) {
		return started;
	}
	ResultStatus anchored = store.Checkpoint();
	if (anchored != ResultStatus::ok) {
		store.Close();
		return anchored;
	}
	return store;
}


inline Result<SegmentStore> SegmentStore::Open(
	IFileSystem& fileSystem,
	std::string_view directory,
	const SegmentStoreConfig& config,
	std::span<uint8> arena)
{
	ResultStatus valid = ValidateConfig(config);
	if (valid != ResultStatus::ok) {
		return valid;
	}
	if (directory.size() > Storage::MaximumDirectoryBytes) {
		return ResultStatus::invalidArgument;
	}
	if (arena.size() < RequiredArenaBytes(config)) {
		return ResultStatus::outOfMemory;
	}

	SegmentStore store(fileSystem, directory, config, arena);

	const Storage::StorePath firstPath = Storage::JoinPath(directory, Storage::AnchorFileName(0).Text());
	const Storage::StorePath secondPath = Storage::JoinPath(directory, Storage::AnchorFileName(1).Text());
	Result<bool> firstExists = Storage::PathExists(fileSystem, firstPath.Text());
	Result<bool> secondExists = Storage::PathExists(fileSystem, secondPath.Text());
	if (!firstExists) {
		return firstExists.Error();
	}
	if (!secondExists) {
		return secondExists.Error();
	}
	if (!*firstExists && !*secondExists) {
		return ResultStatus::noSuchFileOrDirectory;
	}

	Result<std::optional<Storage::Anchor>> first = Storage::ReadAnchorFile(fileSystem, directory, 0, store.pageBuffer);
	if (!first) {
		return first.Error();
	}
	Result<std::optional<Storage::Anchor>> second = Storage::ReadAnchorFile(fileSystem, directory, 1, store.pageBuffer);
	if (!second) {
		return second.Error();
	}

	// The valid anchor with the higher sequence wins. A damaged one is passed over. When one exists, it may have been the newer, so the
	// valid one is used only if the segment it starts at is still there: retirement never removes that segment.
	std::optional<Storage::Anchor> newest = *first;
	if (*second && (!newest || (*second)->anchorSequence > newest->anchorSequence)) {
		newest = *second;
	}
	if (!newest) {
		return ResultStatus::dataCorrupted;
	}
	if (newest->pageSize != config.pageSize || newest->segmentSize != config.segmentSize) {
		return ResultStatus::invalidArgument;
	}
	const bool damagedAnchor = (*firstExists && !*first) || (*secondExists && !*second);
	if (damagedAnchor) {
		std::optional<Storage::FileName> startName = Storage::SegmentFileName(newest->startSegmentSequence);
		if (!startName) {
			return ResultStatus::dataCorrupted;
		}
		const Storage::StorePath startPath = Storage::JoinPath(directory, startName->Text());
		Result<bool> startExists = Storage::PathExists(fileSystem, startPath.Text());
		if (!startExists) {
			return startExists.Error();
		}
		if (!*startExists) {
			return ResultStatus::dataCorrupted;
		}
	}

	store.storeIdentity = newest->storeIdentity;
	store.anchorSequence = newest->anchorSequence;
	store.oldestSegmentSequence = newest->oldestSegmentSequence;
	store.rootPayloadLength = newest->rootPayloadLength;
	store.newestAnchorStart = newest->startSegmentSequence;
	std::ranges::copy(
		std::span<const uint8>(newest->rootPayload).first(newest->rootPayloadLength),
		store.rootBuffer.begin());

	Storage::ScanContext context {
		.fileSystem = fileSystem,
		.directory = directory,
		.pageSize = config.pageSize,
		.segmentSize = config.segmentSize,
		.storeIdentity = newest->storeIdentity,
		.pageBuffer = store.pageBuffer,
		.recordBuffer = store.recordBuffer,
		.rootBuffer = store.rootBuffer,
		.chain = Storage::ChainState {
			.lastCommitSequence = newest->lastCommitSequence,
			.lastCommitChecksum = newest->lastCommitChecksum,
			.rootPayloadLength = newest->rootPayloadLength,
		},
	};

	// Scan consecutive segment files from the anchor's start until the first missing one. Files that are damaged or belong to another
	// store are passed over, and the chain decides what counts.
	uint64 segmentSequence = newest->startSegmentSequence;
	while (true) {
		std::optional<Storage::FileName> name = Storage::SegmentFileName(segmentSequence);
		if (!name) {
			break;
		}
		const Storage::StorePath path = Storage::JoinPath(directory, name->Text());
		Result<bool> exists = Storage::PathExists(fileSystem, path.Text());
		if (!exists) {
			return exists.Error();
		}
		if (!*exists) {
			break;
		}
		FileHandle handle;
		ResultStatus opened = fileSystem.Open(path.Text(), OpenMode::read, handle);
		if (opened != ResultStatus::ok) {
			return opened;
		}
		ResultStatus scanned = Storage::ScanSegment(context, handle, segmentSequence);
		ResultStatus closed = fileSystem.Close(handle);
		if (scanned != ResultStatus::ok) {
			return scanned;
		}
		if (closed != ResultStatus::ok) {
			return closed;
		}
		segmentSequence++;
	}

	store.lastCommitSequence = context.chain.lastCommitSequence;
	store.lastCommitChecksum = context.chain.lastCommitChecksum;
	store.rootPayloadLength = context.chain.rootPayloadLength;

	// New commits never share a segment with the old tail, so no truncation is needed.
	ResultStatus started = store.StartSegment(segmentSequence);
	if (started != ResultStatus::ok) {
		return started;
	}
	// The anchor starts recovery at the open segment, so the segments before it, the torn tail among them, are never scanned again.
	// Retirement after this point never deletes a segment that recovery scans, and the sweep of the database may remove the others.
	ResultStatus anchored = store.Checkpoint();
	if (anchored != ResultStatus::ok) {
		store.Close();
		return anchored;
	}
	return store;
}


inline std::size_t SegmentStore::RequiredArenaBytes(const SegmentStoreConfig& config) {
	if (ValidateConfig(config) != ResultStatus::ok) {
		return 0;
	}
	return LayoutOf(config).totalBytes;
}


inline Result<CommitReceipt> SegmentStore::Commit(std::span<const PageInput> pages, std::span<const uint8> rootPayload) {
	if (!usable) {
		return ResultStatus::ioError;
	}
	if (rootPayload.size() > maximumRootPayloadBytes) {
		return ResultStatus::invalidArgument;
	}
	const std::size_t payloadCapacity = config.pageSize - Storage::PageHeaderBytes;
	for (const PageInput& page : pages) {
		if (page.type == PageType::commitRecord || page.payload.size() > payloadCapacity) {
			return ResultStatus::invalidArgument;
		}
	}

	const std::size_t recordLength = Storage::CommitRecordLength(pages.size(), rootPayload.size());
	const std::size_t recordSlots = Storage::CeilingDivide(recordLength, config.pageSize);
	const std::size_t requiredSlots = pages.size() + recordSlots;
	if (requiredSlots > SlotsPerSegment()) {
		return ResultStatus::transactionTooLarge;
	}

	if (static_cast<std::size_t>(nextFreeSlot) + requiredSlots > SlotsPerSegment()) {
		ResultStatus rolled = RollSegment();
		if (rolled != ResultStatus::ok) {
			usable = false;
			return rolled;
		}
	}

	const uint64 commitSequence = lastCommitSequence + 1;
	Result<uint32> recordChecksum = AppendCommit(pages, rootPayload, commitSequence, recordLength, recordSlots);
	if (!recordChecksum) {
		// A failed commit may have left bytes that recovery could still accept. Sequence numbers are not reused, so the store stops
		// here and the caller reopens it.
		usable = false;
		return recordChecksum.Error();
	}

	CommitReceipt receipt;
	receipt.sequence = commitSequence;
	receipt.segmentSequence = currentSegmentSequence;
	receipt.firstSlot = nextFreeSlot;
	receipt.pageCount = static_cast<uint32>(pages.size());

	nextFreeSlot = static_cast<uint32>(nextFreeSlot + requiredSlots);
	lastCommitSequence = commitSequence;
	lastCommitChecksum = *recordChecksum;
	rootPayloadLength = rootPayload.size();
	std::ranges::copy(rootPayload, rootBuffer.begin());
	return receipt;
}


inline Result<PageAddress> SegmentStore::PredictFirstPageAddress(std::size_t pageCount, std::size_t rootPayloadBytes) const {
	if (rootPayloadBytes > maximumRootPayloadBytes) {
		return ResultStatus::invalidArgument;
	}
	const std::size_t recordSlots = Storage::CeilingDivide(Storage::CommitRecordLength(pageCount, rootPayloadBytes), config.pageSize);
	const std::size_t requiredSlots = pageCount + recordSlots;
	if (requiredSlots > SlotsPerSegment()) {
		return ResultStatus::transactionTooLarge;
	}

	PageAddress address;
	address.segmentSequence = currentSegmentSequence;
	address.slot = nextFreeSlot;
	if (static_cast<std::size_t>(nextFreeSlot) + requiredSlots > SlotsPerSegment()) {
		address.segmentSequence = currentSegmentSequence + 1;
		address.slot = 0;
	}
	return address;
}


inline Result<std::size_t> SegmentStore::ReadPage(PageAddress address, std::span<uint8> payloadOut) {
	Result<PageInfo> info = ReadPageWithInfo(address, payloadOut);
	if (!info) {
		return info.Error();
	}
	return info->payloadLength;
}


inline Result<PageInfo> SegmentStore::ReadPageWithInfo(PageAddress address, std::span<uint8> payloadOut) {
	if (address.slot >= SlotsPerSegment()) {
		return ResultStatus::invalidArgument;
	}
	std::optional<Storage::FileName> name = Storage::SegmentFileName(address.segmentSequence);
	if (!name) {
		return ResultStatus::invalidArgument;
	}
	const Storage::StorePath path = Storage::JoinPath(DirectoryText(), name->Text());
	Result<bool> exists = Storage::PathExists(*fileSystem, path.Text());
	if (!exists) {
		return exists.Error();
	}
	if (!*exists) {
		return ResultStatus::notFound;
	}

	FileHandle handle;
	ResultStatus opened = fileSystem->Open(path.Text(), OpenMode::read, handle);
	if (opened != ResultStatus::ok) {
		return opened;
	}
	Result<bool> complete = Storage::ReadFully(*fileSystem, handle, Storage::SlotOffset(config.pageSize, address.slot), pageBuffer);
	ResultStatus closed = fileSystem->Close(handle);
	if (!complete) {
		return complete.Error();
	}
	if (closed != ResultStatus::ok) {
		return closed;
	}
	if (!*complete || !Storage::PageVerifies(pageBuffer, address.segmentSequence)) {
		return ResultStatus::dataCorrupted;
	}

	const Storage::PageHeader header = Storage::PageHeader::Decode(pageBuffer);
	if (payloadOut.size() < header.payloadLength) {
		return ResultStatus::invalidArgument;
	}
	const std::span<const uint8> payload = std::span<const uint8>(pageBuffer).subspan(Storage::PageHeaderBytes, header.payloadLength);
	std::ranges::copy(payload, payloadOut.begin());

	PageInfo info;
	info.type = header.type;
	info.level = header.level;
	info.objectId = header.objectId;
	info.commitSequence = header.commitSequence;
	info.payloadLength = header.payloadLength;
	return info;
}


inline Result<SlotInspection> SegmentStore::InspectSlot(PageAddress address, std::span<uint8> payloadOut) {
	if (address.slot >= SlotsPerSegment()) {
		return ResultStatus::invalidArgument;
	}
	std::optional<Storage::FileName> name = Storage::SegmentFileName(address.segmentSequence);
	if (!name) {
		return ResultStatus::invalidArgument;
	}
	const Storage::StorePath path = Storage::JoinPath(DirectoryText(), name->Text());
	Result<bool> exists = Storage::PathExists(*fileSystem, path.Text());
	if (!exists) {
		return exists.Error();
	}
	if (!*exists) {
		return ResultStatus::notFound;
	}

	FileHandle handle;
	ResultStatus opened = fileSystem->Open(path.Text(), OpenMode::read, handle);
	if (opened != ResultStatus::ok) {
		return opened;
	}
	Result<bool> complete = Storage::ReadFully(*fileSystem, handle, Storage::SlotOffset(config.pageSize, address.slot), pageBuffer);
	ResultStatus closed = fileSystem->Close(handle);
	if (!complete) {
		return complete.Error();
	}
	if (closed != ResultStatus::ok) {
		return closed;
	}

	SlotInspection inspection;
	if (!*complete) {
		return inspection;
	}
	const uint8 typeByte = pageBuffer[0];
	if (Storage::IsPageTypeByte(typeByte)) {
		if (!Storage::PageVerifies(pageBuffer, address.segmentSequence)) {
			return ResultStatus::dataCorrupted;
		}
		const Storage::PageHeader header = Storage::PageHeader::Decode(pageBuffer);
		if (header.payloadLength > payloadOut.size()) {
			return ResultStatus::invalidArgument;
		}
		std::ranges::copy(
			std::span<const uint8>(pageBuffer).subspan(Storage::PageHeaderBytes, header.payloadLength),
			payloadOut.begin());
		inspection.kind = SlotKind::page;
		inspection.info.type = header.type;
		inspection.info.level = header.level;
		inspection.info.objectId = header.objectId;
		inspection.info.commitSequence = header.commitSequence;
		inspection.info.payloadLength = header.payloadLength;
		return inspection;
	}
	if (typeByte == Storage::CommitRecordTypeByte) {
		const std::size_t recordLength = ByteConverter::Get<uint32, ByteOrder::little>(pageBuffer, 4);
		if (recordLength < Storage::CommitRecordHeaderBytes) {
			return inspection;
		}
		const std::size_t recordSlots = Storage::CeilingDivide(recordLength, config.pageSize);
		if (static_cast<std::size_t>(address.slot) + recordSlots > SlotsPerSegment()) {
			return inspection;
		}
		inspection.kind = SlotKind::record;
		inspection.recordSlots = recordSlots;
	}
	return inspection;
}


inline ResultStatus SegmentStore::Checkpoint() {
	if (!usable) {
		return ResultStatus::ioError;
	}
	// Every commit already synced, so this sync only covers anything that could still be pending.
	ResultStatus synced = fileSystem->Sync(writerHandle);
	if (synced != ResultStatus::ok) {
		usable = false;
		return synced;
	}

	Storage::Anchor anchor;
	anchor.anchorSequence = anchorSequence + 1;
	anchor.storeIdentity = storeIdentity;
	anchor.startSegmentSequence = currentSegmentSequence;
	anchor.oldestSegmentSequence = oldestSegmentSequence;
	anchor.lastCommitSequence = lastCommitSequence;
	anchor.lastCommitChecksum = lastCommitChecksum;
	anchor.pageSize = config.pageSize;
	anchor.segmentSize = config.segmentSize;
	anchor.rootPayloadLength = static_cast<uint32>(rootPayloadLength);
	std::ranges::copy(rootBuffer.first(rootPayloadLength), anchor.rootPayload.begin());

	ResultStatus written = Storage::WriteAnchorFile(*fileSystem, DirectoryText(), pageBuffer, anchor);
	if (written != ResultStatus::ok) {
		return written;
	}
	anchorSequence = anchor.anchorSequence;
	newestAnchorStart = currentSegmentSequence;
	return ResultStatus::ok;
}


inline ResultStatus SegmentStore::RemoveSegment(uint64 segmentSequence) {
	if (!usable) {
		return ResultStatus::ioError;
	}
	if (writerOpen && segmentSequence == currentSegmentSequence) {
		return ResultStatus::invalidArgument;
	}
	std::optional<Storage::FileName> name = Storage::SegmentFileName(segmentSequence);
	if (!name) {
		return ResultStatus::invalidArgument;
	}
	const Storage::StorePath path = Storage::JoinPath(DirectoryText(), name->Text());
	ResultStatus removed = fileSystem->Remove(path.Text());
	if (removed == ResultStatus::noSuchFileOrDirectory) {
		return ResultStatus::ok;
	}
	return removed;
}


inline uint64 SegmentStore::CurrentSegmentSequence() const {
	return currentSegmentSequence;
}


inline uint64 SegmentStore::NewestAnchorStartSequence() const {
	return newestAnchorStart;
}


inline uint64 SegmentStore::OldestSegmentSequence() const {
	return oldestSegmentSequence;
}


inline void SegmentStore::SetOldestSegmentSequence(uint64 segmentSequence) {
	oldestSegmentSequence = segmentSequence;
}


inline ResultStatus SegmentStore::Close() {
	usable = false;
	if (!writerOpen) {
		return ResultStatus::ok;
	}
	writerOpen = false;
	ResultStatus synced = fileSystem->Sync(writerHandle);
	ResultStatus closed = fileSystem->Close(writerHandle);
	if (synced != ResultStatus::ok) {
		return synced;
	}
	return closed;
}


inline uint64 SegmentStore::LastCommitSequence() const {
	return lastCommitSequence;
}


inline std::span<const uint8> SegmentStore::RootPayload() const {
	return std::span<const uint8>(rootBuffer).first(rootPayloadLength);
}


inline SegmentStore::SegmentStore(
	IFileSystem& fileSystemReference,
	std::string_view directoryPath,
	const SegmentStoreConfig& configuration,
	std::span<uint8> arena)
	: fileSystem(&fileSystemReference)
	, config(configuration)
{
	std::ranges::copy(directoryPath, directory.begin());
	directoryLength = directoryPath.size();
	const SegmentStoreArenaLayout layout = LayoutOf(configuration);
	pageBuffer = arena.subspan(layout.pageOffset, layout.pageBytes);
	recordBuffer = arena.subspan(layout.recordOffset, layout.recordBytes);
	rootBuffer = arena.subspan(layout.rootOffset, layout.rootBytes);
}


inline ResultStatus SegmentStore::ValidateConfig(const SegmentStoreConfig& configuration) {
	constexpr uint32 MinimumPageSize = 512U;
	constexpr uint32 MaximumPageSize = 8192U;
	const bool powerOfTwo = configuration.pageSize != 0 && (configuration.pageSize & (configuration.pageSize - 1)) == 0;
	if (!powerOfTwo || configuration.pageSize < MinimumPageSize || configuration.pageSize > MaximumPageSize) {
		return ResultStatus::invalidArgument;
	}
	if (configuration.segmentSize % configuration.pageSize != 0 || configuration.segmentSize / configuration.pageSize < 2) {
		return ResultStatus::invalidArgument;
	}
	return ResultStatus::ok;
}


inline std::string_view SegmentStore::DirectoryText() const {
	return std::string_view(directory.data(), directoryLength);
}


inline uint32 SegmentStore::SlotsPerSegment() const {
	return config.segmentSize / config.pageSize - 1;
}


inline uint32 SegmentStore::SlotCount() const {
	return SlotsPerSegment();
}


inline ResultStatus SegmentStore::StartSegment(uint64 segmentSequence) {
	std::optional<Storage::FileName> name = Storage::SegmentFileName(segmentSequence);
	if (!name) {
		// Every sequence number is used: the store has no file name left.
		return ResultStatus::filled;
	}

	Storage::SegmentHeader header;
	header.pageSize = config.pageSize;
	header.segmentSize = config.segmentSize;
	header.segmentSequence = segmentSequence;
	header.storeIdentity = storeIdentity;
	std::ranges::fill(pageBuffer, uint8 {0});
	header.Encode(pageBuffer);

	const Storage::StorePath path = Storage::JoinPath(DirectoryText(), name->Text());
	FileHandle handle;
	ResultStatus opened = fileSystem->Open(path.Text(), OpenMode::write | OpenMode::create | OpenMode::truncate, handle);
	if (opened != ResultStatus::ok) {
		return opened;
	}
	ResultStatus appended = Storage::WriteFully(*fileSystem, handle, pageBuffer);
	ResultStatus synced = appended == ResultStatus::ok ? fileSystem->Sync(handle) : appended;
	if (synced != ResultStatus::ok) {
		static_cast<void>(fileSystem->Close(handle));
		return synced;
	}

	writerHandle = handle;
	writerOpen = true;
	currentSegmentSequence = segmentSequence;
	nextFreeSlot = 0;
	return ResultStatus::ok;
}


inline ResultStatus SegmentStore::RollSegment() {
	if (writerOpen) {
		writerOpen = false;
		ResultStatus synced = fileSystem->Sync(writerHandle);
		ResultStatus closed = fileSystem->Close(writerHandle);
		if (synced != ResultStatus::ok) {
			return synced;
		}
		if (closed != ResultStatus::ok) {
			return closed;
		}
	}
	return StartSegment(currentSegmentSequence + 1);
}


inline Result<uint32> SegmentStore::AppendCommit(
	std::span<const PageInput> pages,
	std::span<const uint8> rootPayload,
	uint64 commitSequence,
	std::size_t recordLength,
	std::size_t recordSlots)
{
	// Each page's checksum goes into the record's checksum list as the page is written, so the record can be built after its pages
	// without keeping the pages in memory.
	for (std::size_t index = 0; index < pages.size(); index++) {
		const PageInput& input = pages[index];
		Storage::PageHeader header;
		header.type = input.type;
		header.level = input.level;
		header.objectId = input.objectId;
		header.commitSequence = commitSequence;
		header.segmentSequence = currentSegmentSequence;
		header.payloadLength = static_cast<uint32>(input.payload.size());

		std::ranges::fill(pageBuffer, uint8 {0});
		header.Encode(pageBuffer);
		std::ranges::copy(input.payload, pageBuffer.subspan(Storage::PageHeaderBytes).begin());
		Storage::SealBlock(pageBuffer, Storage::PageChecksumOffset);

		ByteConverter::Put<uint32, ByteOrder::little>(
			recordBuffer,
			Storage::CommitRecordChecksumListOffset + Storage::CommitRecordChecksumEntryBytes * index,
			ByteConverter::Get<uint32, ByteOrder::little>(pageBuffer, Storage::PageChecksumOffset));

		ResultStatus appended = Storage::WriteFully(*fileSystem, writerHandle, pageBuffer);
		if (appended != ResultStatus::ok) {
			return appended;
		}
	}

	Storage::CommitRecordHeader recordHeader;
	recordHeader.recordLength = static_cast<uint32>(recordLength);
	recordHeader.commitSequence = commitSequence;
	recordHeader.segmentSequence = currentSegmentSequence;
	recordHeader.previousChecksum = lastCommitChecksum;
	recordHeader.pageCount = static_cast<uint32>(pages.size());
	recordHeader.rootPayloadLength = static_cast<uint32>(rootPayload.size());
	recordHeader.Encode(recordBuffer);
	std::ranges::copy(rootPayload, recordBuffer.subspan(Storage::CommitRecordRootOffset(pages.size())).begin());

	const std::span<uint8> record = recordBuffer.first(recordLength);
	Storage::SealBlock(record, Storage::CommitRecordChecksumOffset);
	const uint32 recordChecksum = ByteConverter::Get<uint32, ByteOrder::little>(record, Storage::CommitRecordChecksumOffset);

	ResultStatus recordAppended = Storage::WriteFully(*fileSystem, writerHandle, record);
	if (recordAppended != ResultStatus::ok) {
		return recordAppended;
	}
	// The record is padded to whole slots, so the next slot starts where the recovery scan looks for it.
	const std::size_t paddingBytes = recordSlots * config.pageSize - recordLength;
	if (paddingBytes > 0) {
		std::ranges::fill(pageBuffer, uint8 {0});
		ResultStatus padded = Storage::WriteFully(*fileSystem, writerHandle, pageBuffer.first(paddingBytes));
		if (padded != ResultStatus::ok) {
			return padded;
		}
	}

	ResultStatus synced = fileSystem->Sync(writerHandle);
	if (synced != ResultStatus::ok) {
		return synced;
	}
	return recordChecksum;
}


}  // namespace EBDB
