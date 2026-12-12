#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Database/EBDB/Storage/FileAccess.h>
#include <Utilities/Database/EBDB/Storage/FileNames.h>
#include <Utilities/Database/EBDB/Storage/Format.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


// The recovery side of the segment store: reading and writing the anchors, and the scan of the segments that adopts the commit chain.
// Everything here works on buffers the caller gives, so the scan allocates nothing.


namespace EBDB::Storage {


// Returned by the scan when a slot cannot be read as a record; the rest of the segment is then a torn tail.
inline constexpr uint32 NoRecord = 0U;


// The commit chain as recovery has adopted it so far, and the root payload of its last commit.
struct ChainState {
	uint64 lastCommitSequence = 0;
	uint32 lastCommitChecksum = 0;
	std::size_t rootPayloadLength = 0;
};


// Everything one scan needs. The spans point into the caller's arena, so the scan allocates nothing.
struct ScanContext {
	IFileSystem& fileSystem;
	std::string_view directory {};
	uint32 pageSize = 0;
	uint32 segmentSize = 0;
	uint64 storeIdentity = 0;
	std::span<uint8> pageBuffer {};
	std::span<uint8> recordBuffer {};
	std::span<uint8> rootBuffer {};
	ChainState chain {};
};


inline std::size_t CeilingDivide(std::size_t numerator, std::size_t denominator) {
	return (numerator + denominator - 1) / denominator;
}


inline std::size_t CommitRecordLength(std::size_t pageCount, std::size_t rootPayloadBytes) {
	return CommitRecordHeaderBytes + CommitRecordChecksumEntryBytes * pageCount + rootPayloadBytes;
}


// Record bytes before the root payload: the header and one checksum per page.
inline std::size_t CommitRecordRootOffset(std::size_t pageCount) {
	return CommitRecordLength(pageCount, 0);
}


inline uint64 SlotOffset(uint32 pageSize, uint64 slot) {
	// Slot 0 of every segment follows the segment header, which occupies the first page-sized region.
	return (slot + 1) * pageSize;
}


// True for the page types a page slot may hold: data, overflow and usage pages. Commit records are checked separately.
inline bool IsPageTypeByte(uint8 typeByte) {
	return typeByte == static_cast<uint8>(PageType::data)
		|| typeByte == static_cast<uint8>(PageType::overflow)
		|| typeByte == static_cast<uint8>(PageType::usage);
}


// A page verifies when its checksum matches, it is a page type, and it was written to the segment that holds it.
inline bool PageVerifies(std::span<const uint8> page, uint64 segmentSequence) {
	if (!BlockChecksumMatches(page, PageChecksumOffset)) {
		return false;
	}
	const PageHeader header = PageHeader::Decode(page);
	if (!IsPageTypeByte(static_cast<uint8>(header.type)) || header.segmentSequence != segmentSequence) {
		return false;
	}
	return header.payloadLength <= page.size() - PageHeaderBytes;
}


// Reads one anchor file. A missing or damaged anchor gives no value; an adapter error is passed on. An anchor of another format version
// fails with notSupported.
inline Result<std::optional<Anchor>> ReadAnchorFile(
	IFileSystem& fileSystem,
	std::string_view directory,
	std::size_t index,
	std::span<uint8> scratch)
{
	const FileName name = AnchorFileName(index);
	const StorePath path = JoinPath(directory, name.Text());
	Result<bool> exists = PathExists(fileSystem, path.Text());
	if (!exists) {
		return exists.Error();
	}
	if (!*exists) {
		return std::optional<Anchor> {};
	}

	FileHandle handle;
	ResultStatus opened = fileSystem.Open(path.Text(), OpenMode::read, handle);
	if (opened != ResultStatus::ok) {
		return opened;
	}
	Result<bool> complete = ReadFully(fileSystem, handle, 0, scratch.first(AnchorBytes));
	ResultStatus closed = fileSystem.Close(handle);
	if (!complete) {
		return complete.Error();
	}
	if (closed != ResultStatus::ok) {
		return closed;
	}
	if (!*complete) {
		return std::optional<Anchor> {};
	}
	if (HasOtherFormatVersion(scratch.first(AnchorBytes), AnchorMagic)) {
		return ResultStatus::notSupported;
	}
	return Anchor::Decode(scratch.first(AnchorBytes));
}


inline ResultStatus WriteAnchorFile(
	IFileSystem& fileSystem,
	std::string_view directory,
	std::span<uint8> scratch,
	const Anchor& anchor)
{
	anchor.Encode(scratch.first(AnchorBytes));
	// The anchors alternate by sequence, so the older one is overwritten and the newer one stays intact until the write has synced.
	const FileName name = AnchorFileName(static_cast<std::size_t>(anchor.anchorSequence % 2));
	const StorePath path = JoinPath(directory, name.Text());
	FileHandle handle;
	ResultStatus opened = fileSystem.Open(path.Text(), OpenMode::write | OpenMode::create | OpenMode::truncate, handle);
	if (opened != ResultStatus::ok) {
		return opened;
	}
	ResultStatus written = WriteFully(fileSystem, handle, scratch.first(AnchorBytes));
	ResultStatus synced = written == ResultStatus::ok ? fileSystem.Sync(handle) : written;
	ResultStatus closed = fileSystem.Close(handle);
	if (written != ResultStatus::ok) {
		return written;
	}
	if (synced != ResultStatus::ok) {
		return synced;
	}
	return closed;
}


// Reads the record that starts at slot and returns how many slots it occupies, or NoRecord when it does not verify.
// A record is adopted only if it continues the chain; a valid record that does not continue it is skipped.
inline Result<uint32> AdoptRecordAt(
	ScanContext& context,
	FileHandle handle,
	uint64 segmentSequence,
	uint32 slot,
	uint32 slotCount)
{
	const std::size_t recordLengthField = ByteConverter::Get<uint32, ByteOrder::little>(context.pageBuffer, 4);
	if (recordLengthField < CommitRecordHeaderBytes || recordLengthField > context.recordBuffer.size()) {
		return NoRecord;
	}
	const std::size_t recordLength = recordLengthField;
	const std::size_t recordSlots = CeilingDivide(recordLength, context.pageSize);
	if (static_cast<std::size_t>(slot) + recordSlots > slotCount) {
		return NoRecord;
	}

	Result<bool> recordRead = ReadFully(
		context.fileSystem,
		handle,
		SlotOffset(context.pageSize, slot),
		context.recordBuffer.first(recordLength));
	if (!recordRead) {
		return recordRead.Error();
	}
	if (!*recordRead) {
		return NoRecord;
	}

	const std::span<const uint8> record = context.recordBuffer.first(recordLength);
	if (!BlockChecksumMatches(record, CommitRecordChecksumOffset)) {
		return NoRecord;
	}
	const CommitRecordHeader header = CommitRecordHeader::Decode(record);
	if (header.recordLength != recordLength || header.segmentSequence != segmentSequence) {
		return NoRecord;
	}
	if (header.pageCount > slot || header.rootPayloadLength > maximumRootPayloadBytes) {
		return NoRecord;
	}
	if (CommitRecordLength(header.pageCount, header.rootPayloadLength) != recordLength) {
		return NoRecord;
	}

	// The pages a record publishes lie directly before it in the same segment. Each must verify, and must match the checksum the
	// record lists for it.
	for (uint32 index = 0; index < header.pageCount; index++) {
		const uint64 pageSlot = static_cast<uint64>(slot) - header.pageCount + index;
		Result<bool> pageRead = ReadFully(
			context.fileSystem,
			handle,
			SlotOffset(context.pageSize, pageSlot),
			context.pageBuffer);
		if (!pageRead) {
			return pageRead.Error();
		}
		if (!*pageRead || !PageVerifies(context.pageBuffer, segmentSequence)) {
			return NoRecord;
		}
		const uint32 listedChecksum = ByteConverter::Get<uint32, ByteOrder::little>(
			record,
			CommitRecordChecksumListOffset + CommitRecordChecksumEntryBytes * index);
		if (listedChecksum != ByteConverter::Get<uint32, ByteOrder::little>(context.pageBuffer, PageChecksumOffset)) {
			return NoRecord;
		}
	}

	ChainState& chain = context.chain;
	const bool continuesChain = header.commitSequence == chain.lastCommitSequence + 1
		&& header.previousChecksum == chain.lastCommitChecksum;
	if (continuesChain) {
		chain.lastCommitSequence = header.commitSequence;
		chain.lastCommitChecksum = ByteConverter::Get<uint32, ByteOrder::little>(record, CommitRecordChecksumOffset);
		chain.rootPayloadLength = header.rootPayloadLength;
		std::ranges::copy(
			record.subspan(CommitRecordRootOffset(header.pageCount), header.rootPayloadLength),
			context.rootBuffer.begin());
	}
	return static_cast<uint32>(recordSlots);
}


// Scans one open segment file from its first slot. Stops at the first slot that is neither a valid data page nor a valid record:
// everything after it is a torn tail, because a commit only starts a new segment after the one before it has synced.
inline ResultStatus ScanSegment(ScanContext& context, FileHandle handle, uint64 segmentSequence) {
	Result<bool> headerRead = ReadFully(
		context.fileSystem,
		handle,
		0,
		context.pageBuffer.first(SegmentHeaderBytes));
	if (!headerRead) {
		return headerRead.Error();
	}
	if (!*headerRead) {
		return ResultStatus::ok;
	}
	if (HasOtherFormatVersion(context.pageBuffer.first(SegmentHeaderBytes), SegmentMagic)) {
		return ResultStatus::notSupported;
	}
	const std::optional<SegmentHeader> header =
		SegmentHeader::Decode(context.pageBuffer.first(SegmentHeaderBytes));
	if (!header
		|| header->pageSize != context.pageSize
		|| header->segmentSize != context.segmentSize
		|| header->segmentSequence != segmentSequence
		|| header->storeIdentity != context.storeIdentity) {
		// Not a segment of this store (a leftover of an earlier one, or a torn create). Nothing in it can be chained.
		return ResultStatus::ok;
	}

	const uint32 slotCount = context.segmentSize / context.pageSize - 1;
	uint32 slot = 0;
	while (slot < slotCount) {
		Result<bool> slotRead = ReadFully(context.fileSystem, handle, SlotOffset(context.pageSize, slot), context.pageBuffer);
		if (!slotRead) {
			return slotRead.Error();
		}
		if (!*slotRead) {
			return ResultStatus::ok;
		}

		const uint8 typeByte = context.pageBuffer[0];
		if (IsPageTypeByte(typeByte)) {
			if (!PageVerifies(context.pageBuffer, segmentSequence)) {
				return ResultStatus::ok;
			}
			slot++;
			continue;
		}
		if (typeByte != CommitRecordTypeByte) {
			return ResultStatus::ok;
		}

		Result<uint32> consumed = AdoptRecordAt(context, handle, segmentSequence, slot, slotCount);
		if (!consumed) {
			return consumed.Error();
		}
		if (*consumed == NoRecord) {
			return ResultStatus::ok;
		}
		slot += *consumed;
	}
	return ResultStatus::ok;
}


}  // namespace EBDB::Storage
