#include <DownloadProtocol.h>
#include <Resume.h>
#include <SectorCsv.h>
#include <StoreImage.h>
#include <StreamSync.h>
#include <SensorRecord.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <vector>


// A StartSectors download end to end on a host: a real store on the W25Q16JV model is filled until its ring wraps, and then, for many start
// positions, the device's stream is built the way the device builds it (the sector of the position from the store, the runs of GetSectorRuns,
// the stage pieces of GetStreamPieces read from the flash in 8 KB stages), the PC synchronizes on the header and decodes the sectors. The
// records that come out at or after the start must be exactly the records the store gives from that position with its cursor.


namespace {


using namespace RingStoreTest;


using SensorStore = RingStore::Store<SensorRecord>;
using Protocol = RingStoreDownloadProtocol;


// Erase units of 4 KB, the sector size of the W25Q16JV model, and a region of eight of them from address 0. The device's region is the same
// shape: its erase units wrap at the last one.
constexpr uint32 eraseUnitBytes = 4096U;
constexpr uint32 regionUnits = 8U;
constexpr uint32 recordsAppended = 2000U;
constexpr uint32 deviceStageBytes = 8192U;
constexpr uint32 pcChunkBytes = 2048U;
constexpr uint64 streamId = 0xA5A5C3C3ULL;


struct Positioned {
	uint64 position = 0;
	SensorRecord record {};
};


// The stream of a StartSectors request, as the device sends it, with what the request decided.
struct DeviceStream {
	std::vector<uint8> bytes;
	uint32 sectorCount = 0;
	uint32 runCount = 0;
	uint16 flags = 0;
	uint32 firstSequence = 0;
};


void WriteLittleEndian(std::vector<uint8>& target, size_t offset, uint64 value, size_t size) {
	for (size_t index = 0; index < size; index++) {
		target[offset + index] = static_cast<uint8>(value >> (8U * index));
	}
}


// The device's answer to StartSectors: the start is the position, or the oldest position when it is below it. A position with no sector gives
// a stream of the header alone. The stage reads follow the pieces of each 8 KB stage, from the flash, as the device reads them.
DeviceStream BuildDeviceStream(FlashRig& rig, SensorStore& store, uint64 fromPosition, uint64 id) {
	DeviceStream stream;
	const uint64 oldestPosition = store.GetOldestPosition();
	const uint64 endPosition = store.GetEndPosition();
	std::array<Protocol::StreamRun, Protocol::MaximumStreamRuns> runs {};
	if (fromPosition < endPosition) {
		const bool clamped = fromPosition < oldestPosition;
		RingStore::SectorPlace place;
		ResultStatus status = store.GetSectorOfPosition(clamped ? oldestPosition : fromPosition, place);
		if (status == ResultStatus::ok) {
			stream.sectorCount = place.sectorsThroughHead;
			stream.firstSequence = place.sequence;
			stream.flags = clamped ? Protocol::SectorFlagStartClamped : static_cast<uint16>(0);
			stream.runCount = static_cast<uint32>(Protocol::GetSectorRuns(0U, place.index, stream.sectorCount, regionUnits, eraseUnitBytes, runs.data()));
		}
		else {
			RING_STORE_EQ(status, ResultStatus::outOfRange);
		}
	}

	const uint64 regionBytes = static_cast<uint64>(stream.sectorCount) * eraseUnitBytes;
	const uint64 total = Protocol::SectorStreamHeaderBytes + regionBytes;
	std::vector<uint8> header(Protocol::SectorStreamHeaderBytes, 0U);
	WriteLittleEndian(header, Protocol::SectorStreamHeaderLayout::magic, Protocol::StreamMagic, 2);
	WriteLittleEndian(header, Protocol::SectorStreamHeaderLayout::version, Protocol::Version, 2);
	WriteLittleEndian(header, Protocol::SectorStreamHeaderLayout::streamId, id, 4);
	WriteLittleEndian(header, Protocol::SectorStreamHeaderLayout::firstSequence, stream.firstSequence, 4);
	WriteLittleEndian(header, Protocol::SectorStreamHeaderLayout::sectorCount, stream.sectorCount, 2);
	WriteLittleEndian(header, Protocol::SectorStreamHeaderLayout::flags, stream.flags, 2);

	stream.bytes.reserve(static_cast<size_t>(total));
	for (uint64 position = 0; position < total; position += deviceStageBytes) {
		const uint64 length = total - position < deviceStageBytes ? total - position : deviceStageBytes;
		std::array<Protocol::StreamPiece, Protocol::MaximumStreamPieces> pieces {};
		const size_t pieceCount = Protocol::GetStreamPieces(runs.data(), stream.runCount, static_cast<size_t>(position), static_cast<size_t>(length), pieces.data());
		for (size_t index = 0; index < pieceCount; index++) {
			const Protocol::StreamPiece& piece = pieces[index];
			for (size_t offset = 0; offset < piece.headerBytes; offset++) {
				stream.bytes.push_back(header[static_cast<size_t>(position) + offset]);
			}

			if (piece.flashBytes > 0) {
				std::vector<uint8> read = ReadRaw(rig.flash, piece.flashAddress, static_cast<uint32>(piece.flashBytes));
				stream.bytes.insert(stream.bytes.end(), read.begin(), read.end());
			}
		}
	}

	RING_STORE_EQ(stream.bytes.size(), static_cast<size_t>(total));
	return stream;
}


// The records the store gives from a position on, with their positions, read with its cursor. A position below the oldest one starts at the
// oldest; a position at or past the end gives none.
std::vector<Positioned> StoreRecordsFrom(SensorStore& store, uint64 fromPosition) {
	std::vector<Positioned> records;
	const uint64 start = fromPosition < store.GetOldestPosition() ? store.GetOldestPosition() : fromPosition;
	if (start >= store.GetEndPosition()) {
		return records;
	}

	SensorStore::Cursor cursor;
	RING_STORE_EQ(store.Seek(start, cursor), ResultStatus::ok);
	while (true) {
		SensorRecord record {};
		ResultStatus status = cursor.Next(record);
		if (status == ResultStatus::notFound) {
			break;
		}

		RING_STORE_EQ(status, ResultStatus::ok);
		if (status != ResultStatus::ok) {
			break;
		}

		Positioned entry;
		entry.position = cursor.GetPosition() - 1U;
		entry.record = record;
		records.push_back(entry);
	}

	return records;
}


bool SameRecord(const SensorRecord& left, const SensorRecord& right) {
	bool same = left.unixMs == right.unixMs && left.latitude == right.latitude && left.longitude == right.longitude &&
		left.heartRate == right.heartRate && left.altitude == right.altitude;
	for (uint32 axis = 0; axis < 3U; axis++) {
		same = same && left.gyro[axis] == right.gyro[axis] && left.accel[axis] == right.accel[axis];
	}

	return same;
}


// The PC's side: the stream is fed in transfers of pcChunkBytes, the synchronizer finds the header, and the sectors are decoded. The records
// at or after the start come out with their positions, and the header's fields are returned.
std::vector<Positioned> PcDecode(const DeviceStream& stream, uint64 fromPosition, uint32 slotsPerSector, uint16& flags, uint32& firstSequence, uint32& sectorCount)
{
	RingStoreTool::StreamSynchronizer synchronizer(static_cast<uint32>(streamId), 65536U);
	std::vector<uint8> image;
	for (size_t start = 0; start < stream.bytes.size(); start += pcChunkBytes) {
		const size_t count = stream.bytes.size() - start < pcChunkBytes ? stream.bytes.size() - start : pcChunkBytes;
		RING_STORE_TRUE(synchronizer.Feed(std::span<const uint8>(stream.bytes.data() + start, count), image));
	}

	RING_STORE_TRUE(synchronizer.IsSynchronized());
	const std::array<uint8, Protocol::StreamHeaderBytes>& header = synchronizer.GetHeader();
	firstSequence = static_cast<uint32>(header[Protocol::SectorStreamHeaderLayout::firstSequence]) |
		(static_cast<uint32>(header[Protocol::SectorStreamHeaderLayout::firstSequence + 1]) << 8U) |
		(static_cast<uint32>(header[Protocol::SectorStreamHeaderLayout::firstSequence + 2]) << 16U) |
		(static_cast<uint32>(header[Protocol::SectorStreamHeaderLayout::firstSequence + 3]) << 24U);
	sectorCount = static_cast<uint32>(header[Protocol::SectorStreamHeaderLayout::sectorCount]) |
		(static_cast<uint32>(header[Protocol::SectorStreamHeaderLayout::sectorCount + 1]) << 8U);
	flags = static_cast<uint16>(header[Protocol::SectorStreamHeaderLayout::flags] | (header[Protocol::SectorStreamHeaderLayout::flags + 1] << 8U));
	RING_STORE_EQ(image.size(), static_cast<size_t>(sectorCount) * eraseUnitBytes);

	std::vector<Positioned> records;
	RingStoreTool::DecodeStoreImage(std::span<const uint8>(image), eraseUnitBytes, [&](uint32 sequence, uint32 slot, const SensorRecord& record) {
		uint64 position = RingStoreTool::SlotPosition(sequence, slot, slotsPerSector);
		if (position >= fromPosition) {
			Positioned entry;
			entry.position = position;
			entry.record = record;
			records.push_back(entry);
		}
	});

	uint64 counted = 0;
	for (uint32 index = 0; index < sectorCount; index++) {
		counted += RingStoreTool::CountSectorRecords(std::span<const uint8>(image.data() + static_cast<size_t>(index) * eraseUnitBytes, eraseUnitBytes), eraseUnitBytes);
	}

	RING_STORE_EQ(counted, static_cast<uint64>(RingStoreTool::DecodeStoreImage(std::span<const uint8>(image), eraseUnitBytes, [](uint32, uint32, const SensorRecord&) {}).records));
	return records;
}


// Checks one start position: the device's stream decodes to the store's records from it, with the header's sector count and first sequence.
// wrapped counts the streams whose runs wrap the region's end.
void CheckStart(FlashRig& rig, SensorStore& store, uint64 fromPosition, uint32& wrapped) {
	DeviceStream stream = BuildDeviceStream(rig, store, fromPosition, streamId);
	uint16 flags = 0;
	uint32 firstSequence = 0;
	uint32 sectorCount = 0;
	std::vector<Positioned> decoded = PcDecode(stream, fromPosition, RingStoreTool::SlotsPerSector(eraseUnitBytes), flags, firstSequence, sectorCount);
	RING_STORE_EQ(sectorCount, stream.sectorCount);
	RING_STORE_EQ(firstSequence, stream.firstSequence);
	RING_STORE_EQ(flags, stream.flags);
	if (stream.runCount == 2) {
		wrapped++;
	}

	const bool clamped = fromPosition < store.GetOldestPosition() && fromPosition < store.GetEndPosition();
	RING_STORE_EQ((flags & Protocol::SectorFlagStartClamped) != 0, clamped);

	std::vector<Positioned> expected = StoreRecordsFrom(store, fromPosition);
	RING_STORE_EQ(decoded.size(), expected.size());
	if (decoded.size() == expected.size()) {
		for (size_t index = 0; index < expected.size(); index++) {
			RING_STORE_EQ(decoded[index].position, expected[index].position);
			RING_STORE_TRUE(SameRecord(decoded[index].record, expected[index].record));
		}
	}
}


// Records 2000 into an eight-sector region: the ring keeps seven sectors, so the oldest position is well above zero and the ring wraps.
void TestSectorsFromEveryStart() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	SensorStore store(rig.flash, RingStore::Region{ 0, regionUnits });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < recordsAppended; index++) {
		RING_STORE_EQ(store.Append(MakeRecord(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_TRUE(store.GetOldestPosition() > 0);
	RING_STORE_EQ(store.GetSlotsPerSector(), RingStoreTool::SlotsPerSector(eraseUnitBytes));

	uint32 wrapped = 0;
	// Every position from the clamp below the oldest to past the end, in steps that land on sector starts, inside sectors and in the head.
	for (uint64 position = 0; position <= store.GetEndPosition() + 1U; position += 37U) {
		CheckStart(rig, store, position, wrapped);
	}

	// The sector starts, the oldest and the newest positions, and the end.
	const uint64 slots = store.GetSlotsPerSector();
	const uint64 firstSectorStart = (store.GetOldestPosition() / slots + 1U) * slots;
	CheckStart(rig, store, store.GetOldestPosition(), wrapped);
	CheckStart(rig, store, firstSectorStart, wrapped);
	CheckStart(rig, store, store.GetEndPosition() - 1U, wrapped);
	CheckStart(rig, store, store.GetEndPosition(), wrapped);
	RING_STORE_TRUE(wrapped > 0);
}


// A start at the end, or past it: the stream is the header alone, with no sector, and no record comes out.
void TestStartAtOrPastEndIsEmpty() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	SensorStore store(rig.flash, RingStore::Region{ 0, regionUnits });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 300U; index++) {
		RING_STORE_EQ(store.Append(MakeRecord(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	const uint64 end = store.GetEndPosition();
	RING_STORE_EQ(end, 300U);
	for (uint64 position : { end, end + 1U, end + 5000U }) {
		DeviceStream stream = BuildDeviceStream(rig, store, position, streamId);
		RING_STORE_EQ(stream.sectorCount, 0U);
		RING_STORE_EQ(stream.bytes.size(), static_cast<size_t>(Protocol::SectorStreamHeaderBytes));
		uint16 flags = 0;
		uint32 firstSequence = 0;
		uint32 sectorCount = 0;
		std::vector<Positioned> decoded = PcDecode(stream, position, RingStoreTool::SlotsPerSector(eraseUnitBytes), flags, firstSequence, sectorCount);
		RING_STORE_EQ(sectorCount, 0U);
		RING_STORE_EQ(flags, 0U);
		RING_STORE_EQ(decoded.size(), 0U);
	}
}


// A start below the oldest position: the stream begins at the oldest sector, with the start-clamped flag, and every record of the store comes out.
void TestStartBelowOldestIsClamped() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	SensorStore store(rig.flash, RingStore::Region{ 0, regionUnits });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < recordsAppended; index++) {
		RING_STORE_EQ(store.Append(MakeRecord(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	uint32 wrapped = 0;
	CheckStart(rig, store, 0U, wrapped);
	DeviceStream stream = BuildDeviceStream(rig, store, 0U, streamId);
	RING_STORE_TRUE((stream.flags & Protocol::SectorFlagStartClamped) != 0);
	RING_STORE_EQ(stream.firstSequence, store.GetOldestPosition() / store.GetSlotsPerSector() + 1U);
	RING_STORE_EQ(stream.sectorCount, store.SectorCount());
}


std::string ReadTextFile(const std::filesystem::path& path) {
	std::string content;
	std::FILE* file = std::fopen(path.string().c_str(), "rb");
	RING_STORE_TRUE(file != nullptr);
	if (file == nullptr) {
		return content;
	}

	std::array<char, 4096> chunk {};
	size_t count = 0;
	while ((count = std::fread(chunk.data(), 1, chunk.size(), file)) > 0) {
		content.append(chunk.data(), count);
	}

	std::fclose(file);
	return content;
}


void WriteTextFile(const std::filesystem::path& path, const std::string& content, const char* mode) {
	std::FILE* file = std::fopen(path.string().c_str(), mode);
	RING_STORE_TRUE(file != nullptr);
	if (file == nullptr) {
		return;
	}

	std::fwrite(content.data(), 1, content.size(), file);
	std::fclose(file);
}


// Feeds the first limit bytes of a stream to a sector writer on the CSV at path, in pcChunkBytes transfers. The header is written first when
// writeHeader is set. Returns the rows the writer wrote.
uint64 WriteStreamToCsv(const std::vector<uint8>& bytes, size_t limit, uint64 fromPosition, const std::filesystem::path& path, const char* mode,
	bool writeHeader)
{
	std::FILE* file = std::fopen(path.string().c_str(), mode);
	RING_STORE_TRUE(file != nullptr);
	if (file == nullptr) {
		return 0;
	}

	if (writeHeader) {
		RingStoreTool::WriteCsvHeader(file);
	}

	RingStoreTool::StreamSynchronizer synchronizer(static_cast<uint32>(streamId), 65536U);
	RingStoreTool::SectorStreamWriter writer(synchronizer, file, fromPosition, eraseUnitBytes, RingStoreTool::SlotsPerSector(eraseUnitBytes));
	for (size_t start = 0; start < limit; start += pcChunkBytes) {
		const size_t count = limit - start < pcChunkBytes ? limit - start : pcChunkBytes;
		RING_STORE_TRUE(writer.Feed(std::span<const uint8>(bytes.data() + start, count)));
	}

	RING_STORE_TRUE(!writer.Failed());
	std::fclose(file);
	return writer.GetWritten();
}


// The number of bytes of text through its first lines newlines.
size_t BytesThroughLines(const std::string& text, size_t lines) {
	size_t offset = 0;
	for (size_t line = 0; line < lines; line++) {
		const size_t newline = text.find('\n', offset);
		if (newline == std::string::npos) {
			return offset;
		}

		offset = newline + 1;
	}

	return offset;
}


// The resume of a CSV that holds keptBytes of the rows (the rest is the lost tail): the file is cut to the kept bytes, then the stream from
// the position after its last row is written on. The result is the CSV of an uncut run.
void ResumeFromCsv(FlashRig& rig, SensorStore& store, const std::filesystem::path& path, const std::string& fullCsv, const std::string& cutCsv,
	size_t keptBytes, uint64 expectedLastPosition)
{
	WriteTextFile(path, cutCsv.substr(0, keptBytes) + "1234,", "wb");
	std::string content = ReadTextFile(path);
	RingStoreTool::ResumePoint point;
	std::string error;
	RING_STORE_TRUE(RingStoreTool::ReadResumePoint(content, point, error));
	RING_STORE_TRUE(!point.fromOldest);
	RING_STORE_EQ(point.keepBytes, keptBytes);
	RING_STORE_EQ(point.lastPosition, expectedLastPosition);
	WriteTextFile(path, content.substr(0, point.keepBytes), "wb");

	const uint64 from = point.lastPosition + 1U;
	DeviceStream rest = BuildDeviceStream(rig, store, from, streamId);
	WriteStreamToCsv(rest.bytes, rest.bytes.size(), from, path, "ab", false);
	RING_STORE_TRUE(ReadTextFile(path) == fullCsv);
}


// The CSV of a sector download is written sector by sector. A stream that stops after two and a half sectors leaves the rows of the two whole
// sectors in the file, and nothing of the third. A resume from that file, with a torn row after it, gives the CSV of an uncut run byte for
// byte: once from the end of the file, and once from inside a sector, after the file is cut ten rows early.
void TestCutStreamKeepsWholeSectors() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	SensorStore store(rig.flash, RingStore::Region{ 0, regionUnits });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < recordsAppended; index++) {
		RING_STORE_EQ(store.Append(MakeRecord(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	const std::filesystem::path directory = std::filesystem::temp_directory_path();
	const std::filesystem::path fullPath = directory / "ringstore_cut_full.csv";
	const std::filesystem::path cutPath = directory / "ringstore_cut_cut.csv";
	const std::filesystem::path resumePath = directory / "ringstore_cut_resume.csv";

	const std::vector<Positioned> everything = StoreRecordsFrom(store, 0U);
	DeviceStream full = BuildDeviceStream(rig, store, 0U, streamId);
	const uint64 fullRows = WriteStreamToCsv(full.bytes, full.bytes.size(), 0U, fullPath, "wb", true);
	const std::string fullCsv = ReadTextFile(fullPath);
	RING_STORE_EQ(fullRows, everything.size());
	RING_STORE_EQ(static_cast<uint64>(std::count(fullCsv.begin(), fullCsv.end(), '\n')), everything.size() + 1U);

	// The stream stops after two and a half sectors of region bytes.
	const size_t cutBytes = static_cast<size_t>(Protocol::SectorStreamHeaderBytes) + 2U * eraseUnitBytes + eraseUnitBytes / 2U;
	const uint64 cutRows = WriteStreamToCsv(full.bytes, cutBytes, 0U, cutPath, "wb", true);
	const std::string cutCsv = ReadTextFile(cutPath);
	uint64 wholeSectorRecords = 0;
	for (uint32 index = 0; index < 2U; index++) {
		const size_t offset = static_cast<size_t>(Protocol::SectorStreamHeaderBytes) + static_cast<size_t>(index) * eraseUnitBytes;
		wholeSectorRecords += RingStoreTool::CountSectorRecords(std::span<const uint8>(full.bytes.data() + offset, eraseUnitBytes), eraseUnitBytes);
	}

	RING_STORE_TRUE(wholeSectorRecords > 0);
	RING_STORE_EQ(cutRows, wholeSectorRecords);
	RING_STORE_EQ(static_cast<uint64>(std::count(cutCsv.begin(), cutCsv.end(), '\n')), wholeSectorRecords + 1U);
	RING_STORE_TRUE(fullCsv.compare(0, cutCsv.size(), cutCsv) == 0);

	// Resume from the end of the cut file, with a torn row after it.
	const size_t wholeBytes = BytesThroughLines(cutCsv, static_cast<size_t>(wholeSectorRecords) + 1U);
	RING_STORE_EQ(wholeBytes, cutCsv.size());
	ResumeFromCsv(rig, store, resumePath, fullCsv, cutCsv, cutCsv.size(), everything[static_cast<size_t>(wholeSectorRecords) - 1U].position);

	// Resume from inside the second sector: the file keeps the rows up to ten before the end of the cut.
	const size_t keptRows = static_cast<size_t>(wholeSectorRecords) - 10U;
	ResumeFromCsv(rig, store, resumePath, fullCsv, cutCsv, BytesThroughLines(cutCsv, keptRows + 1U), everything[keptRows - 1U].position);

	std::error_code code;
	std::filesystem::remove(fullPath, code);
	std::filesystem::remove(cutPath, code);
	std::filesystem::remove(resumePath, code);
}


}


int main() {
	TestSectorsFromEveryStart();
	TestStartAtOrPastEndIsEmpty();
	TestStartBelowOldestIsClamped();
	TestCutStreamKeepsWholeSectors();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreDownloadSectors: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreDownloadSectors: all checks passed\n");
	return 0;
}
