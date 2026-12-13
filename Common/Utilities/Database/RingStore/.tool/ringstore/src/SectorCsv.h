#pragma once
#include <SensorRecord.h>
#include <Utilities/DataTypes.h>
#include <cinttypes>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "Resume.h"
#include "StoreImage.h"
#include "StreamSync.h"


// The CSV of a sector download, written as the stream arrives. The writer takes the bytes of a sector stream, and each whole erase unit of
// region bytes is decoded, its rows are written at or after the start position, and the file is flushed, before the next sector is taken.
// So a download that stops after k sectors leaves the rows of those k sectors in the file, and at most the sector in flight is lost. The
// decode totals are kept as the sectors come, so the summary needs no image of the whole stream.


namespace RingStoreTool {


// Writes the header line of the CSV. A new file gets it first.
inline void WriteCsvHeader(std::FILE* csv) {
	std::fprintf(csv, "%s\n", std::string(CsvHeaderLine).c_str());
}


// Writes one record row, with its position first. Returns false when the write fails.
inline bool WriteCsvRow(std::FILE* csv, uint64 position, const SensorRecord& record) {
	const int written = std::fprintf(
		csv,
		"%llu,%llu,%" PRId32 ",%" PRId32 ",%d,%d,%d,%d,%d,%d,%u,%d\n",
		static_cast<unsigned long long>(position),
		static_cast<unsigned long long>(record.unixMs),
		record.latitude,
		record.longitude,
		record.gyro[0],
		record.gyro[1],
		record.gyro[2],
		record.accel[0],
		record.accel[1],
		record.accel[2],
		static_cast<unsigned int>(record.heartRate),
		record.altitude);
	return written > 0;
}


// The writer of a sector stream: the synchronizer finds the stream header, and the sectors that follow it are written to the CSV one by one.
// Only sectors the stream has completed are written, so the file never holds a partial sector.
class SectorStreamWriter {
	StreamSynchronizer& synchronizer;
	std::FILE* csv;
	uint64 from;
	uint32 eraseUnitBytes;
	uint32 slotsPerSector;
	// The region bytes not yet written as a sector: at most one sector and the bytes of one transfer.
	std::vector<uint8> pending;
	uint64 receivedBytes = 0;
	uint64 sectorsDone = 0;
	bool failed = false;
	DecodeTotals totals;
	uint64 written = 0;
	std::optional<uint64> firstWritten;
	uint64 lastWritten = 0;

public:
	// The synchronizer must be the one of the stream's id. csv is open for writing and gets the rows from position from on.
	SectorStreamWriter(StreamSynchronizer& synchronizer, std::FILE* csv, uint64 from, uint32 eraseUnitBytes, uint32 slotsPerSector)
		: synchronizer(synchronizer), csv(csv), from(from), eraseUnitBytes(eraseUnitBytes), slotsPerSector(slotsPerSector) {
	}


	// Takes the next transfer of the stream. Returns false once the CSV cannot be written.
	bool Feed(std::span<const uint8> chunk) {
		const size_t before = pending.size();
		synchronizer.Feed(chunk, pending);
		receivedBytes += pending.size() - before;
		while (eraseUnitBytes > 0 && pending.size() >= eraseUnitBytes) {
			WriteSector(std::span<const uint8>(pending.data(), eraseUnitBytes));
			pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(eraseUnitBytes));
			sectorsDone++;
		}

		return !failed;
	}


	// The region bytes received so far, without the stream header.
	uint64 GetReceivedBytes() const {
		return receivedBytes;
	}


	// The whole erase units written, one per sector of the stream.
	uint64 GetSectorsDone() const {
		return sectorsDone;
	}


	// True when region bytes of a sector that is not complete are still waiting.
	bool HasPartialSector() const {
		return !pending.empty();
	}


	// True once a row or a flush has failed.
	bool Failed() const {
		return failed;
	}


	// The decode totals of the sectors written so far, as DecodeStoreImage gives them for the whole stream.
	const DecodeTotals& GetTotals() const {
		return totals;
	}


	// The rows written, and the positions of the first and the last one.
	uint64 GetWritten() const {
		return written;
	}


	std::optional<uint64> GetFirstWritten() const {
		return firstWritten;
	}


	uint64 GetLastWritten() const {
		return lastWritten;
	}


private:
	// Decodes one whole sector, writes its rows at or after the start, and flushes the file. A sector after a failure is not written.
	void WriteSector(std::span<const uint8> sector) {
		if (failed) {
			return;
		}

		const DecodeTotals part = DecodeStoreImage(sector, eraseUnitBytes, [&](uint32 sequence, uint32 slot, const SensorRecord& record) {
			const uint64 position = SlotPosition(sequence, slot, slotsPerSector);
			if (position < from) {
				return;
			}

			if (!WriteCsvRow(csv, position, record)) {
				failed = true;
				return;
			}

			written++;
			if (!firstWritten.has_value()) {
				firstWritten = position;
			}

			lastWritten = position;
		});

		Merge(part);
		if (std::fflush(csv) != 0) {
			failed = true;
		}
	}


	// Adds the totals of one sector to the totals of the stream. Sectors come in sequence order, so the time steps between two sectors are
	// the ones DecodeStoreImage finds over the whole stream.
	void Merge(const DecodeTotals& part) {
		const bool firstValid = totals.sectorsValid == 0;
		totals.sectorsValid += part.sectorsValid;
		totals.sectorsBlank += part.sectorsBlank;
		totals.sectorsDamaged += part.sectorsDamaged;
		if (part.sectorsValid > 0) {
			if (firstValid) {
				totals.firstSequence = part.firstSequence;
			}

			totals.lastSequence = part.lastSequence;
		}

		if (part.haveRecords) {
			if (!totals.haveRecords) {
				totals.haveRecords = true;
				totals.firstRecordMs = part.firstRecordMs;
				totals.firstPosition = part.firstPosition;
			}
			else if (part.firstRecordMs < totals.lastRecordMs) {
				totals.timeSteps.push_back(TimeStep{ part.firstPosition, totals.lastRecordMs - part.firstRecordMs });
			}

			totals.timeSteps.insert(totals.timeSteps.end(), part.timeSteps.begin(), part.timeSteps.end());
			totals.lastRecordMs = part.lastRecordMs;
			totals.lastPosition = part.lastPosition;
		}

		totals.records += part.records;
		totals.crcFailures += part.crcFailures;
	}
};


}
