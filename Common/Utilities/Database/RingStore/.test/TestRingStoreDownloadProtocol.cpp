#include <DownloadProtocol.h>
#include <InfoDecode.h>
#include <StreamSync.h>
#include "TestSupport.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <vector>


// The version 3 download protocol: the GetInfo answer and the sector stream header encode and decode at the offsets the protocol states (the
// expected offsets are written here, not taken from the layout), a sector list is split into the runs the ring makes, and the pieces of a
// stage over two runs read the flash in order. The sector stream's header is found by the synchronizer with its magic, version and stream id.


namespace {


using namespace RingStoreTest;


using Protocol = RingStoreDownloadProtocol;


constexpr std::uint32_t eraseUnitBytes = 65536U;
constexpr std::uint32_t eraseUnitCount = 240U;


void WriteLittleEndian(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint64_t value, std::size_t size) {
	for (std::size_t index = 0; index < size; index++) {
		bytes[offset + index] = static_cast<std::uint8_t>(value >> (8U * index));
	}
}


// A GetInfo answer of version 3 with the fields a device of the 15 MB region reports, at the offsets of the protocol.
std::vector<std::uint8_t> MakeInfoAnswer(std::uint32_t version) {
	std::vector<std::uint8_t> answer(84U, 0U);
	WriteLittleEndian(answer, 0, version, 4);
	WriteLittleEndian(answer, 4, 0U, 4);
	WriteLittleEndian(answer, 8, 15U * 1048576U, 4);
	WriteLittleEndian(answer, 12, eraseUnitBytes, 4);
	WriteLittleEndian(answer, 16, 32U, 4);
	WriteLittleEndian(answer, 20, 36U, 4);
	WriteLittleEndian(answer, 24, 0U, 4);
	WriteLittleEndian(answer, 28, 0U, 4);
	WriteLittleEndian(answer, 32, 0U, 4);
	WriteLittleEndian(answer, 36, 0U, 4);
	WriteLittleEndian(answer, 40, 0x1122334455667788ULL, 8);
	WriteLittleEndian(answer, 48, 0U, 4);
	WriteLittleEndian(answer, 52, 240U, 4);
	WriteLittleEndian(answer, 56, 0x0000000100000042ULL, 8);
	WriteLittleEndian(answer, 64, 0x0000000100000900ULL, 8);
	WriteLittleEndian(answer, 72, 1819U, 4);
	WriteLittleEndian(answer, 76, 240U, 4);
	WriteLittleEndian(answer, 80, 5U, 4);
	return answer;
}


// The offsets and sizes the protocol states, written out: a change of the layout must change this test too.
void TestInfoLayoutOffsets() {
	using Layout = Protocol::InfoLayout;
	RING_STORE_EQ(Layout::version, 0);
	RING_STORE_EQ(Layout::streamBytesSent, 40);
	RING_STORE_EQ(Layout::eraseUnitsTotal, 52);
	RING_STORE_EQ(Layout::oldestPosition, 56);
	RING_STORE_EQ(Layout::endPosition, 64);
	RING_STORE_EQ(Layout::slotsPerSector, 72);
	RING_STORE_EQ(Layout::sectorCount, 76);
	RING_STORE_EQ(Layout::streamSectorCount, 80);
	RING_STORE_EQ(Layout::size, 84);
	RING_STORE_EQ(Protocol::Version, 3);
	RING_STORE_EQ(static_cast<unsigned>(Protocol::State::Preparing), 5);
	RING_STORE_EQ(static_cast<unsigned>(Protocol::Request::StartSectors), 5);
}


// A version 3 answer decodes to the fields it was written with, the positions and the sector counts included.
void TestInfoDecodesPositions() {
	std::vector<std::uint8_t> answer = MakeInfoAnswer(3U);
	RingStoreTool::DeviceInfo info;
	std::string error;
	RING_STORE_TRUE(RingStoreTool::DecodeInfo(std::span<const std::uint8_t>(answer), info, error));
	RING_STORE_EQ(info.version, 3);
	RING_STORE_EQ(info.eraseUnitBytes, eraseUnitBytes);
	RING_STORE_TRUE(info.streamBytesSent == 0x1122334455667788ULL);
	RING_STORE_TRUE(info.oldestPosition == 0x0000000100000042ULL);
	RING_STORE_TRUE(info.endPosition == 0x0000000100000900ULL);
	RING_STORE_EQ(info.slotsPerSector, 1819);
	RING_STORE_EQ(info.sectorCount, 240);
	RING_STORE_EQ(info.streamSectorCount, 5);
	RING_STORE_EQ(info.state, Protocol::State::Idle);
}


// Another protocol version is refused with both versions in the message; a short answer is refused with its size.
void TestInfoRefusesOtherVersionsAndShortAnswers() {
	std::vector<std::uint8_t> old = MakeInfoAnswer(2U);
	RingStoreTool::DeviceInfo info;
	std::string error;
	RING_STORE_TRUE(!RingStoreTool::DecodeInfo(std::span<const std::uint8_t>(old), info, error));
	RING_STORE_TRUE(error.find("version 2") != std::string::npos);
	RING_STORE_TRUE(error.find("needs version 3") != std::string::npos);

	std::vector<std::uint8_t> shortAnswer(56U, 0U);
	WriteLittleEndian(shortAnswer, 0, 3U, 4);
	RING_STORE_TRUE(!RingStoreTool::DecodeInfo(std::span<const std::uint8_t>(shortAnswer), info, error));
	RING_STORE_TRUE(error == "GetInfo answered 56 bytes, expected 84");
}


// The sector stream header: magic, version, stream id, first sequence, sector count and flags at their offsets, 16 bytes, which the synchronizer
// finds after stale bytes whatever its offset and length fields say.
std::vector<std::uint8_t> MakeSectorHeader(std::uint32_t streamId, std::uint32_t firstSequence, std::uint16_t sectorCount, std::uint16_t flags) {
	std::vector<std::uint8_t> header(16U, 0U);
	WriteLittleEndian(header, 0, Protocol::StreamMagic, 2);
	WriteLittleEndian(header, 2, Protocol::Version, 2);
	WriteLittleEndian(header, 4, streamId, 4);
	WriteLittleEndian(header, 8, firstSequence, 4);
	WriteLittleEndian(header, 12, sectorCount, 2);
	WriteLittleEndian(header, 14, flags, 2);
	return header;
}


void TestSectorHeaderSynchronizes() {
	const std::uint32_t streamId = 0x0BADF00DU;
	std::vector<std::uint8_t> stale(100U, 0x5AU);
	std::vector<std::uint8_t> header = MakeSectorHeader(streamId, 77U, 3U, Protocol::SectorFlagStartClamped);
	std::vector<std::uint8_t> body(3U * eraseUnitBytes, 0x3CU);
	std::vector<std::uint8_t> stream = stale;
	stream.insert(stream.end(), header.begin(), header.end());
	stream.insert(stream.end(), body.begin(), body.end());

	RingStoreTool::StreamSynchronizer synchronizer(streamId, 65536U);
	std::vector<std::uint8_t> out;
	RING_STORE_TRUE(synchronizer.Feed(std::span<const std::uint8_t>(stream), out));
	RING_STORE_TRUE(synchronizer.IsSynchronized());
	RING_STORE_EQ(synchronizer.GetSkippedBytes(), 100U);
	RING_STORE_TRUE(out == body);
	const std::array<std::uint8_t, Protocol::StreamHeaderBytes>& decoded = synchronizer.GetHeader();
	RING_STORE_TRUE(decoded[8] == 77U && decoded[9] == 0U && decoded[12] == 3U && decoded[13] == 0U);
	RING_STORE_TRUE(decoded[14] == 1U && decoded[15] == 0U);
}


// A sector stream header of another stream id is not this stream's: the synchronizer skips it, as it skips a StartRead header of another id.
void TestSectorHeaderOfAnotherStreamIsSkipped() {
	std::vector<std::uint8_t> other = MakeSectorHeader(0x11111111U, 1U, 1U, 0U);
	std::vector<std::uint8_t> mine = MakeSectorHeader(0x22222222U, 9U, 1U, 0U);
	std::vector<std::uint8_t> stream = other;
	stream.insert(stream.end(), mine.begin(), mine.end());
	stream.push_back(0xEEU);

	RingStoreTool::StreamSynchronizer synchronizer(0x22222222U, 65536U);
	std::vector<std::uint8_t> out;
	RING_STORE_TRUE(synchronizer.Feed(std::span<const std::uint8_t>(stream), out));
	RING_STORE_EQ(synchronizer.GetSkippedBytes(), 16U);
	RING_STORE_EQ(out.size(), 1U);
	RING_STORE_EQ(synchronizer.GetHeader()[8], 9U);
}


// A sector list is split into runs at the region's last erase unit: none for no sector, one run without a wrap, and two runs when it wraps.
void TestSectorRunsSplitAtTheWrap() {
	Protocol::StreamRun runs[Protocol::MaximumStreamRuns] {};
	RING_STORE_EQ(Protocol::GetSectorRuns(0U, 0U, 0U, eraseUnitCount, eraseUnitBytes, runs), 0U);

	RING_STORE_EQ(Protocol::GetSectorRuns(0U, 2U, 3U, 8U, 4096U, runs), 1U);
	RING_STORE_EQ(runs[0].flashAddress, 2U * 4096U);
	RING_STORE_EQ(runs[0].bytes, 3U * 4096U);

	RING_STORE_EQ(Protocol::GetSectorRuns(0U, 6U, 4U, 8U, 4096U, runs), 2U);
	RING_STORE_EQ(runs[0].flashAddress, 6U * 4096U);
	RING_STORE_EQ(runs[0].bytes, 2U * 4096U);
	RING_STORE_EQ(runs[1].flashAddress, 0U);
	RING_STORE_EQ(runs[1].bytes, 2U * 4096U);

	// A single sector at the last erase unit: one run, the last unit alone.
	RING_STORE_EQ(Protocol::GetSectorRuns(0U, 7U, 1U, 8U, 4096U, runs), 1U);
	RING_STORE_EQ(runs[0].flashAddress, 7U * 4096U);
	RING_STORE_EQ(runs[0].bytes, 4096U);

	// The region's start address is added to every run.
	RING_STORE_EQ(Protocol::GetSectorRuns(0x1000U, 7U, 2U, 8U, 4096U, runs), 2U);
	RING_STORE_EQ(runs[0].flashAddress, 0x1000U + 7U * 4096U);
	RING_STORE_EQ(runs[1].flashAddress, 0x1000U);
	RING_STORE_EQ(runs[1].bytes, 4096U);
}


// A stage of the sector stream that starts 100 bytes before the wrap: its bytes are the end of the first run, then the start of the second.
void TestStagePiecesFollowTheRuns() {
	Protocol::StreamRun runs[Protocol::MaximumStreamRuns] {};
	RING_STORE_EQ(Protocol::GetSectorRuns(0U, 6U, 4U, 8U, 4096U, runs), 2U);
	const std::size_t runCount = 2;
	// The stream position of region byte 2 * 4096 - 100 is the header plus that offset.
	const std::size_t position = Protocol::StreamHeaderBytes + 2U * 4096U - 100U;
	std::array<Protocol::StreamPiece, Protocol::MaximumStreamPieces> pieces {};
	const std::size_t pieceCount = Protocol::GetStreamPieces(runs, runCount, position, 300U, pieces.data());
	RING_STORE_EQ(pieceCount, 2U);
	RING_STORE_EQ(pieces[0].headerBytes, 0U);
	RING_STORE_EQ(pieces[0].flashAddress, 8U * 4096U - 100U);
	RING_STORE_EQ(pieces[0].flashBytes, 100U);
	RING_STORE_EQ(pieces[1].flashAddress, 0U);
	RING_STORE_EQ(pieces[1].flashBytes, 200U);
}


// The stream of one sector of the device's erase units: the first stage holds the header and the first bytes of the sector, and its region
// piece reads from the sector's erase unit.
void TestSingleSectorStreamPieces() {
	Protocol::StreamRun runs[Protocol::MaximumStreamRuns] {};
	RING_STORE_EQ(Protocol::GetSectorRuns(0U, 5U, 1U, eraseUnitCount, eraseUnitBytes, runs), 1U);
	std::array<Protocol::StreamPiece, Protocol::MaximumStreamPieces> pieces {};
	const std::size_t pieceCount = Protocol::GetStreamPieces(runs, 1U, 0U, 8192U, pieces.data());
	RING_STORE_EQ(pieceCount, 2U);
	RING_STORE_EQ(pieces[0].headerBytes, Protocol::StreamHeaderBytes);
	RING_STORE_EQ(pieces[1].flashAddress, 5U * eraseUnitBytes);
	RING_STORE_EQ(pieces[1].flashBytes, 8192U - Protocol::StreamHeaderBytes);
}


}


int main() {
	TestInfoLayoutOffsets();
	TestInfoDecodesPositions();
	TestInfoRefusesOtherVersionsAndShortAnswers();
	TestSectorHeaderSynchronizes();
	TestSectorHeaderOfAnotherStreamIsSkipped();
	TestSectorRunsSplitAtTheWrap();
	TestStagePiecesFollowTheRuns();
	TestSingleSectorStreamPieces();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreDownloadProtocol: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreDownloadProtocol: all checks passed\n");
	return 0;
}
