#pragma once
#include <Utilities/Checksum/CRC/Engine/CrcTable.h>
#include <Utilities/Checksum/CRC/Preset/Crc32C.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>


// The on-disk layout of the segment store. docs/format.md describes every field; the offsets here must match it. Every multi-byte
// integer is little-endian (ByteConverter), and every checksum is CRC-32C over the block with its own checksum field counted as zero.


namespace EBDB::Storage {


// The CRC of the blocks: CRC-32C, with the table engine, which is faster than the bitwise one and costs one table of flash.
using BlockCrc = Checksum::Crc32C::With<Checksum::CrcTable>;

// The format of segments and anchors. The database is unreleased, so version 1 is the only one. A block with the right magic and another
// version is refused with notSupported.
inline constexpr uint16 FormatVersion = 1U;
inline constexpr std::size_t FormatVersionOffset = 4;

inline constexpr std::size_t SegmentHeaderBytes = 36;
inline constexpr std::size_t SegmentHeaderChecksumOffset = 32;

inline constexpr std::size_t AnchorBytes = 132;
inline constexpr std::size_t AnchorChecksumOffset = 128;

inline constexpr std::size_t PageHeaderBytes = 48;
inline constexpr std::size_t PageChecksumOffset = 44;
inline constexpr std::size_t CleanerKeyBytes = 16;

inline constexpr std::size_t CommitRecordHeaderBytes = 48;
inline constexpr std::size_t CommitRecordChecksumOffset = 40;
inline constexpr std::size_t CommitRecordChecksumListOffset = 48;
inline constexpr std::size_t CommitRecordChecksumEntryBytes = 4;


// CRC-32C of a block whose own checksum field, a 4-byte field at checksumOffset, counts as zero.
inline uint32 BlockChecksum(std::span<const uint8> block, std::size_t checksumOffset) {
	const std::array<uint8, 4> zeros {};
	BlockCrc crc;
	crc.Add(block.first(checksumOffset));
	crc.Add(zeros);
	crc.Add(block.subspan(checksumOffset + zeros.size()));
	return crc.Get();
}


// Writes the checksum of the block into its field.
inline void SealBlock(std::span<uint8> block, std::size_t checksumOffset) {
	ByteConverter::Put<uint32, ByteOrder::little>(block, checksumOffset, BlockChecksum(block, checksumOffset));
}


// True when the block's stored checksum matches its contents.
inline bool BlockChecksumMatches(std::span<const uint8> block, std::size_t checksumOffset) {
	return ByteConverter::Get<uint32, ByteOrder::little>(block, checksumOffset) == BlockChecksum(block, checksumOffset);
}


// Checksum of the store's genesis record: the value the first commit chains from.
inline uint32 GenesisChecksum(uint64 storeIdentity) {
	std::array<uint8, 8> identityBytes {};
	ByteConverter::Put<uint64, ByteOrder::little>(identityBytes, 0, storeIdentity);
	BlockCrc crc;
	crc.Add(identityBytes);
	return crc.Get();
}


// The first slot of every segment file. Encoded fields are written; the checksum is sealed by Encode.
struct SegmentHeader {
	uint32 pageSize = 0;
	uint32 segmentSize = 0;
	uint64 segmentSequence = 0;
	uint64 storeIdentity = 0;


	inline void Encode(std::span<uint8> target) const;

	static inline std::optional<SegmentHeader> Decode(std::span<const uint8> source);
};


// One of the two alternating anchor files. Encode seals the checksum.
struct Anchor {
	uint64 anchorSequence = 0;
	uint64 storeIdentity = 0;
	uint64 startSegmentSequence = 0;
	uint64 oldestSegmentSequence = 0;
	uint64 lastCommitSequence = 0;
	uint32 lastCommitChecksum = 0;
	uint32 pageSize = 0;
	uint32 segmentSize = 0;
	uint32 rootPayloadLength = 0;
	std::array<uint8, maximumRootPayloadBytes> rootPayload {};


	inline void Encode(std::span<uint8> target) const;

	static inline std::optional<Anchor> Decode(std::span<const uint8> source);
};


// The header at the start of every page slot. The checksum is sealed over the whole page by the caller.
struct PageHeader {
	PageType type = PageType::data;
	uint8 level = 0;
	uint32 objectId = 0;
	uint64 commitSequence = 0;
	uint64 segmentSequence = 0;
	uint32 payloadLength = 0;
	uint32 checksum = 0;


	inline void Encode(std::span<uint8> target) const;

	static inline PageHeader Decode(std::span<const uint8> source);
};


// The header of a commit record. The record is followed by pageCount checksums and the root payload. The checksum covers
// recordLength bytes and is sealed by the caller.
struct CommitRecordHeader {
	uint32 recordLength = 0;
	uint64 commitSequence = 0;
	uint64 segmentSequence = 0;
	uint32 previousChecksum = 0;
	uint32 pageCount = 0;
	uint32 rootPayloadLength = 0;
	uint32 checksum = 0;


	inline void Encode(std::span<uint8> target) const;

	static inline CommitRecordHeader Decode(std::span<const uint8> source);
};


// The magic of the segment header, and of the anchor, as their first four bytes.
inline constexpr std::array<uint8, 4> SegmentMagic = {'E', 'B', 'D', 'S'};
inline constexpr std::array<uint8, 4> AnchorMagic = {'E', 'B', 'D', 'A'};
inline constexpr uint8 CommitRecordTypeByte = static_cast<uint8>(PageType::commitRecord);


// Fills a reserved or unused range with zeros, so the encoded bytes never depend on what the buffer held before.
inline void ZeroRange(std::span<uint8> target, std::size_t offset, std::size_t length) {
	std::ranges::fill(target.subspan(offset, length), uint8 {0});
}


inline void CopyBytes(std::span<uint8> target, std::size_t offset, std::span<const uint8> source) {
	std::ranges::copy(source, target.subspan(offset).begin());
}


inline bool MagicMatches(std::span<const uint8> source, std::span<const uint8> magic) {
	return std::ranges::equal(source.first(magic.size()), magic);
}


// True when a block of at least FormatVersionOffset + 2 bytes carries the magic but another format version. Such a block is refused as
// notSupported, not treated as damaged.
inline bool HasOtherFormatVersion(std::span<const uint8> block, std::span<const uint8> magic) {
	return MagicMatches(block, magic) && ByteConverter::Get<uint16, ByteOrder::little>(block, FormatVersionOffset) != FormatVersion;
}


inline void SegmentHeader::Encode(std::span<uint8> target) const {
	ZeroRange(target, 0, SegmentHeaderBytes);
	CopyBytes(target, 0, SegmentMagic);
	ByteConverter::Put<uint16, ByteOrder::little>(target, 4, FormatVersion);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 8, pageSize);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 12, segmentSize);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 16, segmentSequence);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 24, storeIdentity);
	SealBlock(target.first(SegmentHeaderBytes), SegmentHeaderChecksumOffset);
}


inline std::optional<SegmentHeader> SegmentHeader::Decode(std::span<const uint8> source) {
	if (source.size() < SegmentHeaderBytes) {
		return std::nullopt;
	}
	const std::span<const uint8> header = source.first(SegmentHeaderBytes);
	if (!MagicMatches(header, SegmentMagic) || ByteConverter::Get<uint16, ByteOrder::little>(header, 4) != FormatVersion) {
		return std::nullopt;
	}
	if (!BlockChecksumMatches(header, SegmentHeaderChecksumOffset)) {
		return std::nullopt;
	}

	SegmentHeader decoded;
	decoded.pageSize = ByteConverter::Get<uint32, ByteOrder::little>(header, 8);
	decoded.segmentSize = ByteConverter::Get<uint32, ByteOrder::little>(header, 12);
	decoded.segmentSequence = ByteConverter::Get<uint64, ByteOrder::little>(header, 16);
	decoded.storeIdentity = ByteConverter::Get<uint64, ByteOrder::little>(header, 24);
	return decoded;
}


inline void Anchor::Encode(std::span<uint8> target) const {
	ZeroRange(target, 0, AnchorBytes);
	CopyBytes(target, 0, AnchorMagic);
	ByteConverter::Put<uint16, ByteOrder::little>(target, 4, FormatVersion);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 8, anchorSequence);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 16, storeIdentity);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 24, startSegmentSequence);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 32, oldestSegmentSequence);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 40, lastCommitSequence);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 48, lastCommitChecksum);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 52, pageSize);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 56, segmentSize);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 60, rootPayloadLength);
	CopyBytes(target, 64, rootPayload);
	SealBlock(target.first(AnchorBytes), AnchorChecksumOffset);
}


inline std::optional<Anchor> Anchor::Decode(std::span<const uint8> source) {
	if (source.size() < AnchorBytes) {
		return std::nullopt;
	}
	const std::span<const uint8> anchorBytes = source.first(AnchorBytes);
	if (!MagicMatches(anchorBytes, AnchorMagic) || ByteConverter::Get<uint16, ByteOrder::little>(anchorBytes, 4) != FormatVersion) {
		return std::nullopt;
	}
	if (!BlockChecksumMatches(anchorBytes, AnchorChecksumOffset)) {
		return std::nullopt;
	}

	Anchor decoded;
	decoded.anchorSequence = ByteConverter::Get<uint64, ByteOrder::little>(anchorBytes, 8);
	decoded.storeIdentity = ByteConverter::Get<uint64, ByteOrder::little>(anchorBytes, 16);
	decoded.startSegmentSequence = ByteConverter::Get<uint64, ByteOrder::little>(anchorBytes, 24);
	decoded.oldestSegmentSequence = ByteConverter::Get<uint64, ByteOrder::little>(anchorBytes, 32);
	decoded.lastCommitSequence = ByteConverter::Get<uint64, ByteOrder::little>(anchorBytes, 40);
	decoded.lastCommitChecksum = ByteConverter::Get<uint32, ByteOrder::little>(anchorBytes, 48);
	decoded.pageSize = ByteConverter::Get<uint32, ByteOrder::little>(anchorBytes, 52);
	decoded.segmentSize = ByteConverter::Get<uint32, ByteOrder::little>(anchorBytes, 56);
	decoded.rootPayloadLength = ByteConverter::Get<uint32, ByteOrder::little>(anchorBytes, 60);
	if (decoded.rootPayloadLength > maximumRootPayloadBytes) {
		return std::nullopt;
	}
	std::ranges::copy(anchorBytes.subspan(64, maximumRootPayloadBytes), decoded.rootPayload.begin());
	return decoded;
}


inline void PageHeader::Encode(std::span<uint8> target) const {
	ZeroRange(target, 0, PageHeaderBytes);
	target[0] = static_cast<uint8>(type);
	target[1] = level;
	ByteConverter::Put<uint32, ByteOrder::little>(target, 4, objectId);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 8, commitSequence);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 16, segmentSequence);
	// The cleaner key bytes at 24..39 stay zero until the cleaner exists.
	ByteConverter::Put<uint32, ByteOrder::little>(target, 40, payloadLength);
	ByteConverter::Put<uint32, ByteOrder::little>(target, PageChecksumOffset, checksum);
}


inline PageHeader PageHeader::Decode(std::span<const uint8> source) {
	PageHeader decoded;
	decoded.type = static_cast<PageType>(source[0]);
	decoded.level = source[1];
	decoded.objectId = ByteConverter::Get<uint32, ByteOrder::little>(source, 4);
	decoded.commitSequence = ByteConverter::Get<uint64, ByteOrder::little>(source, 8);
	decoded.segmentSequence = ByteConverter::Get<uint64, ByteOrder::little>(source, 16);
	decoded.payloadLength = ByteConverter::Get<uint32, ByteOrder::little>(source, 40);
	decoded.checksum = ByteConverter::Get<uint32, ByteOrder::little>(source, PageChecksumOffset);
	return decoded;
}


inline void CommitRecordHeader::Encode(std::span<uint8> target) const {
	ZeroRange(target, 0, CommitRecordHeaderBytes);
	target[0] = CommitRecordTypeByte;
	ByteConverter::Put<uint32, ByteOrder::little>(target, 4, recordLength);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 8, commitSequence);
	ByteConverter::Put<uint64, ByteOrder::little>(target, 16, segmentSequence);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 24, previousChecksum);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 28, pageCount);
	ByteConverter::Put<uint32, ByteOrder::little>(target, 32, rootPayloadLength);
	ByteConverter::Put<uint32, ByteOrder::little>(target, CommitRecordChecksumOffset, checksum);
}


inline CommitRecordHeader CommitRecordHeader::Decode(std::span<const uint8> source) {
	CommitRecordHeader decoded;
	decoded.recordLength = ByteConverter::Get<uint32, ByteOrder::little>(source, 4);
	decoded.commitSequence = ByteConverter::Get<uint64, ByteOrder::little>(source, 8);
	decoded.segmentSequence = ByteConverter::Get<uint64, ByteOrder::little>(source, 16);
	decoded.previousChecksum = ByteConverter::Get<uint32, ByteOrder::little>(source, 24);
	decoded.pageCount = ByteConverter::Get<uint32, ByteOrder::little>(source, 28);
	decoded.rootPayloadLength = ByteConverter::Get<uint32, ByteOrder::little>(source, 32);
	decoded.checksum = ByteConverter::Get<uint32, ByteOrder::little>(source, CommitRecordChecksumOffset);
	return decoded;
}


}  // namespace EBDB::Storage
