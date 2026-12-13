#pragma once
#include <Utilities/Checksum/Crc/Engine/CrcTable.h>
#include <Utilities/Checksum/Crc/Preset/Crc32IsoHdlc.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


// The on-flash layout of the ring store. Each erase unit of the region is one sector: a 32-byte header, then slots of
// sizeof(Record) + 4 bytes, each slot being the record and the CRC-32 of its bytes. Every multi-byte integer is little-endian.
// The README describes every field.


namespace RingStore {


// The CRC of the records and of the headers: CRC-32 (ISO-HDLC) with the table engine.
using SlotChecksum = Checksum::Crc32IsoHdlc::With<Checksum::CrcTable>;

inline constexpr uint32 sectorMagic = 0x474C5252U;     // "RRLG" in little-endian order.
inline constexpr uint16 formatVersion = 2U;             // The version written. Version 1 headers carry the first record's time and are still read.
inline constexpr uint16 formatVersionWithFirstTime = 1U;
inline constexpr uint32 sectorHeaderBytes = 32U;
inline constexpr uint32 sectorHeaderCoveredBytes = 20U;  // The bytes the header CRC covers: the fields, up to the CRC itself.
inline constexpr uint32 sectorHeaderChecksumOffset = 20U;
inline constexpr uint32 slotChecksumBytes = 4U;


// The state of a sector's header as read from the part. Blank: every byte is erased. Valid: the header checks out for the
// record size. Damaged: anything else, which the store erases before it uses the sector.
enum class SectorState : uint8 {
	blank,
	valid,
	damaged
};


// The fields of a valid sector header.
struct SectorHeader {
	uint32 sequence = 0;
};


// The CRC of a run of bytes.
inline uint32 ComputeChecksum(std::span<const uint8> bytes) {
	SlotChecksum checksum;
	checksum.Add(bytes);
	return checksum.Get();
}


// True when every byte is erased (FFh). An erased slot or header is blank, and it ends the records of a sector.
inline bool IsErased(std::span<const uint8> bytes) {
	for (uint8 value : bytes) {
		if (value != 0xFFU) {
			return false;
		}
	}

	return true;
}


// The 32 bytes of a sector header: the magic, the version, the record size, the sequence, 8 bytes that are zero in version 2 (in
// version 1 they hold the first record's time, which the store no longer uses), the CRC of the bytes before it, and zero padding.
inline std::array<uint8, sectorHeaderBytes> EncodeSectorHeader(uint16 recordSize, uint32 sequence) {
	std::array<uint8, sectorHeaderBytes> bytes {};
	std::span<uint8> view(bytes);
	ByteConverter::Put<uint32, ByteOrder::little>(view, 0, sectorMagic);
	ByteConverter::Put<uint16, ByteOrder::little>(view, 4, formatVersion);
	ByteConverter::Put<uint16, ByteOrder::little>(view, 6, recordSize);
	ByteConverter::Put<uint32, ByteOrder::little>(view, 8, sequence);
	ByteConverter::Put<uint32, ByteOrder::little>(view, sectorHeaderChecksumOffset, ComputeChecksum(view.first(sectorHeaderCoveredBytes)));
	return bytes;
}


// Reads a valid header of the record size. False for a bad magic, version (1 or 2), size, CRC or sequence 0 (the store numbers its
// sectors from 1). The 8 bytes of a version 1 header's time are covered by the CRC and ignored.
inline bool DecodeSectorHeader(std::span<const uint8> bytes, uint16 recordSize, SectorHeader& header) {
	if (bytes.size() < sectorHeaderBytes) {
		return false;
	}

	if (ByteConverter::Get<uint32, ByteOrder::little>(bytes, 0) != sectorMagic) {
		return false;
	}

	uint16 version = ByteConverter::Get<uint16, ByteOrder::little>(bytes, 4);
	if (version != formatVersion && version != formatVersionWithFirstTime) {
		return false;
	}

	if (ByteConverter::Get<uint16, ByteOrder::little>(bytes, 6) != recordSize) {
		return false;
	}

	uint32 storedChecksum = ByteConverter::Get<uint32, ByteOrder::little>(bytes, sectorHeaderChecksumOffset);
	if (storedChecksum != ComputeChecksum(bytes.first(sectorHeaderCoveredBytes))) {
		return false;
	}

	uint32 sequence = ByteConverter::Get<uint32, ByteOrder::little>(bytes, 8);
	if (sequence == 0) {
		return false;
	}

	header.sequence = sequence;
	return true;
}


}
