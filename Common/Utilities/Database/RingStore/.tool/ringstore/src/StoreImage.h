#pragma once
#include <SensorRecord.h>
#include <Utilities/Database/RingStore/Format.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>
#include <utility>
#include <vector>


// The decoder of a ring store image: the bytes of the region as the device streams them. It uses the on-flash format of Format.h, so
// the PC reads the store the way the device writes it. The decoder is header-only, so the host tests of the ring store include it too.


namespace RingStoreTool {


// A place where the record time goes back, in the order the records were decoded: the position of the record that is earlier than the
// one before it, and by how many milliseconds it is earlier.
struct TimeStep {
	uint64 position = 0;
	uint64 movedBackMs = 0;
};


// The totals of one decode.
struct DecodeTotals {
	// Sectors whose header checks out, sectors that are erased, and sectors with another header.
	uint32 sectorsValid = 0;
	uint32 sectorsBlank = 0;
	uint32 sectorsDamaged = 0;
	// Slots whose CRC checks out, and programmed slots whose CRC does not.
	uint64 records = 0;
	uint64 crcFailures = 0;
	// The sequence numbers of the first and the last valid sector in the order they were decoded.
	uint32 firstSequence = 0;
	uint32 lastSequence = 0;
	// The times of the first and the last good record, in the order they were decoded, read from the record's own time field.
	bool haveRecords = false;
	uint64 firstRecordMs = 0;
	uint64 lastRecordMs = 0;
	// The positions of the first and the last good record: (sequence - 1) times the slots of a sector, plus the slot.
	uint64 firstPosition = 0;
	uint64 lastPosition = 0;
	// Each place where a record's time is earlier than the one before it. A store that keeps the records in order has none.
	std::vector<TimeStep> timeSteps;
};


// One valid sector: its sequence and its index in the image.
struct DecodedSector {
	uint32 sequence = 0;
	uint32 index = 0;
};


// Reads a little-endian uint32 at offset of bytes.
inline uint32 ReadLittleEndian32(std::span<const uint8> bytes, size_t offset) {
	return static_cast<uint32>(bytes[offset]) | (static_cast<uint32>(bytes[offset + 1]) << 8U) | (static_cast<uint32>(bytes[offset + 2]) << 16U) |
		(static_cast<uint32>(bytes[offset + 3]) << 24U);
}


// The records a store holds in the region without a wrap, with erase-ahead on (the store's default): the sector after the head is kept
// erased, so one erase unit of the region is not usable. Every other sector holds the slots that fit after its header.
inline uint64 UsableRecordCount(uint32 regionBytes, uint32 eraseUnitBytes, uint32 recordBytes) {
	uint32 slotBytes = recordBytes + static_cast<uint32>(RingStore::slotChecksumBytes);
	uint32 slotsPerSector = (eraseUnitBytes - RingStore::sectorHeaderBytes) / slotBytes;
	uint64 sectorCount = regionBytes / eraseUnitBytes;
	return (sectorCount - 1U) * slotsPerSector;
}


// The slots of a sector of an erase unit: the records one sector holds, as the store lays them out (the header first, then the slots).
inline uint32 SlotsPerSector(uint32 eraseUnitBytes) {
	return (eraseUnitBytes - RingStore::sectorHeaderBytes) / (static_cast<uint32>(sizeof(SensorRecord)) + RingStore::slotChecksumBytes);
}


// The position of a slot of a sector: (sequence - 1) times the slots of a sector, plus the slot, as the store numbers its records.
inline uint64 SlotPosition(uint32 sequence, uint32 slot, uint32 slotsPerSector) {
	return static_cast<uint64>(sequence - 1U) * slotsPerSector + slot;
}


// Decodes the image in sequence order. image holds whole erase units from the region's first byte; a partial unit at its end is not
// decoded. Each sector is visited in the order of its sequence, so after a wrap the oldest record comes first. Each good record is passed
// to onRecord(sequence, slot, record), in that order; a slot with a bad CRC is counted and skipped, and the first erased slot ends a sector.
// The result is the totals of the decode.
template <typename OnRecord>
DecodeTotals DecodeStoreImage(std::span<const uint8> image, uint32 eraseUnitBytes, OnRecord onRecord) {
	DecodeTotals totals;
	uint32 sectorCount = static_cast<uint32>(image.size() / eraseUnitBytes);
	std::vector<DecodedSector> sectors;
	sectors.reserve(sectorCount);

	for (uint32 index = 0; index < sectorCount; index++) {
		std::span<const uint8> header = image.subspan(static_cast<size_t>(index) * eraseUnitBytes, RingStore::sectorHeaderBytes);
		if (RingStore::IsErased(header)) {
			totals.sectorsBlank++;
			continue;
		}

		RingStore::SectorHeader decoded;
		if (!RingStore::DecodeSectorHeader(header, static_cast<uint16>(sizeof(SensorRecord)), decoded)) {
			totals.sectorsDamaged++;
			continue;
		}

		sectors.push_back(DecodedSector{ decoded.sequence, index });
	}

	totals.sectorsValid = static_cast<uint32>(sectors.size());
	std::sort(sectors.begin(), sectors.end(), [](const DecodedSector& left, const DecodedSector& right) {
		return left.sequence < right.sequence;
	});

	const uint32 slotBytes = static_cast<uint32>(sizeof(SensorRecord)) + RingStore::slotChecksumBytes;
	const uint32 slotsPerSector = (eraseUnitBytes - RingStore::sectorHeaderBytes) / slotBytes;
	for (size_t sectorPosition = 0; sectorPosition < sectors.size(); sectorPosition++) {
		const DecodedSector& sector = sectors[sectorPosition];
		if (sectorPosition == 0) {
			totals.firstSequence = sector.sequence;
		}

		totals.lastSequence = sector.sequence;
		size_t sectorStart = static_cast<size_t>(sector.index) * eraseUnitBytes;
		for (uint32 slot = 0; slot < slotsPerSector; slot++) {
			size_t slotStart = sectorStart + RingStore::sectorHeaderBytes + static_cast<size_t>(slot) * slotBytes;
			std::span<const uint8> slotBytesView = image.subspan(slotStart, slotBytes);
			if (RingStore::IsErased(slotBytesView)) {
				break;
			}

			uint32 stored = ReadLittleEndian32(slotBytesView, sizeof(SensorRecord));
			uint32 computed = RingStore::ComputeChecksum(slotBytesView.first(sizeof(SensorRecord)));
			if (stored != computed) {
				totals.crcFailures++;
				continue;
			}

			SensorRecord record{};
			std::memcpy(&record, slotBytesView.data(), sizeof(SensorRecord));
			const uint64 position = static_cast<uint64>(sector.sequence - 1U) * slotsPerSector + slot;
			if (!totals.haveRecords) {
				totals.haveRecords = true;
				totals.firstRecordMs = record.unixMs;
				totals.firstPosition = position;
			}
			else if (record.unixMs < totals.lastRecordMs) {
				totals.timeSteps.push_back(TimeStep{ position, totals.lastRecordMs - record.unixMs });
			}

			totals.lastRecordMs = record.unixMs;
			totals.lastPosition = position;
			totals.records++;
			onRecord(sector.sequence, slot, record);
		}
	}

	return totals;
}


// The good records of one whole erase unit, counted as the stream hands the sectors over, for the progress line.
inline uint64 CountSectorRecords(std::span<const uint8> sector, uint32 eraseUnitBytes) {
	return DecodeStoreImage(sector, eraseUnitBytes, [](uint32, uint32, const SensorRecord&) {}).records;
}


}
