#include <DownloadProtocol.h>
#include <StreamSync.h>
#include "TestSupport.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <vector>


// The stream synchronizer of the ring store download (StreamSync.h): the header of the stream the PC asked for is found after stale data, and the
// region bytes after it come out exactly. Every expected value comes from the protocol (the header layout, the sizes the spec gives, the
// error text), never from the synchronizer's output.


namespace {


using namespace RingStoreTest;


// The stream the PC asks for, and a stream of an earlier run that the device may still have in the pipe.
constexpr std::uint32_t streamId = 0x12345678U;
constexpr std::uint32_t otherStreamId = 0x87654321U;
constexpr std::uint32_t regionOffset = 0x00010000U;
constexpr std::uint32_t regionLength = 1000U;
constexpr std::size_t headerBytes = RingStoreDownloadProtocol::StreamHeaderBytes;
constexpr std::size_t staleLimit = 65536U;
constexpr std::size_t junkPatternBytes = 49U * 64U;


using Layout = RingStoreDownloadProtocol::StreamHeaderLayout;


void WriteLittleEndian16(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint16_t value) {
	bytes[offset] = static_cast<std::uint8_t>(value & 0xFFU);
	bytes[offset + 1] = static_cast<std::uint8_t>((value >> 8U) & 0xFFU);
}


void WriteLittleEndian32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value) {
	for (std::size_t index = 0; index < 4U; index++) {
		bytes[offset + index] = static_cast<std::uint8_t>((value >> (8U * index)) & 0xFFU);
	}
}


// The stream header as the device writes it: magic, version, stream id, offset and length, little-endian.
std::vector<std::uint8_t> MakeHeader(std::uint32_t headerStreamId, std::uint32_t headerOffset, std::uint32_t headerLength) {
	std::vector<std::uint8_t> header(headerBytes, 0U);
	WriteLittleEndian16(header, Layout::magic, RingStoreDownloadProtocol::StreamMagic);
	WriteLittleEndian16(header, Layout::version, static_cast<std::uint16_t>(RingStoreDownloadProtocol::Version));
	WriteLittleEndian32(header, Layout::streamId, headerStreamId);
	WriteLittleEndian32(header, Layout::offset, headerOffset);
	WriteLittleEndian32(header, Layout::length, headerLength);
	return header;
}


// Stale bytes of an earlier stream: a pattern that never forms a header.
std::vector<std::uint8_t> MakeJunk(std::size_t count) {
	std::vector<std::uint8_t> junk(count, 0U);
	for (std::size_t index = 0; index < count; index++) {
		junk[index] = static_cast<std::uint8_t>(index * 7U + 1U);
	}

	return junk;
}


// The region bytes of the stream: a pattern of its own, different from the junk.
std::vector<std::uint8_t> MakeRegion(std::size_t count) {
	std::vector<std::uint8_t> region(count, 0U);
	for (std::size_t index = 0; index < count; index++) {
		region[index] = static_cast<std::uint8_t>(index * 13U + 5U);
	}

	return region;
}


// Joins the parts of a stream, in order, into one buffer.
std::vector<std::uint8_t> Join(const std::vector<std::uint8_t>& first, const std::vector<std::uint8_t>& second) {
	std::vector<std::uint8_t> joined = first;
	joined.insert(joined.end(), second.begin(), second.end());
	return joined;
}


// Stale bytes, then the header of the stream, then its region bytes, all in one Feed.
void TestSkipsStaleBytesBeforeHeader() {
	const std::vector<std::uint8_t> region = MakeRegion(regionLength);
	const std::vector<std::uint8_t> stream = Join(
		Join(MakeJunk(junkPatternBytes), MakeHeader(streamId, regionOffset, regionLength)),
		region);

	RingStoreTool::StreamSynchronizer synchronizer(streamId, regionOffset, regionLength);
	std::vector<std::uint8_t> out;
	RING_STORE_TRUE(synchronizer.Feed(std::span<const std::uint8_t>(stream), out));
	RING_STORE_TRUE(synchronizer.IsSynchronized());
	RING_STORE_TRUE(!synchronizer.Failed());
	RING_STORE_EQ(synchronizer.GetSkippedBytes(), junkPatternBytes);
	RING_STORE_EQ(out.size(), regionLength);
	RING_STORE_TRUE(out == region);
}


// A header of another stream id has the right magic, but it is not the header of this stream: its bytes are skipped, and the header with
// the right id is taken. Here the wrong header is followed by 10 filler bytes, so 16 + 10 = 26 bytes are skipped.
void TestSkipsHeaderOfAnotherStream() {
	const std::vector<std::uint8_t> region = MakeRegion(regionLength);
	const std::vector<std::uint8_t> filler = MakeJunk(10U);
	const std::vector<std::uint8_t> stream = Join(
		Join(
			Join(MakeHeader(otherStreamId, regionOffset, regionLength), filler),
			MakeHeader(streamId, regionOffset, regionLength)),
		region);

	RingStoreTool::StreamSynchronizer synchronizer(streamId, regionOffset, regionLength);
	std::vector<std::uint8_t> out;
	RING_STORE_TRUE(synchronizer.Feed(std::span<const std::uint8_t>(stream), out));
	RING_STORE_TRUE(synchronizer.IsSynchronized());
	RING_STORE_EQ(synchronizer.GetSkippedBytes(), headerBytes + 10U);
	RING_STORE_TRUE(out == region);
}


// More than 64 KB of stale bytes and no header: the synchronizer fails with the error text, in chunks of 1000 bytes.
void TestFailsAfterTooManyStaleBytes() {
	const std::vector<std::uint8_t> junk = MakeJunk(70000U);
	RingStoreTool::StreamSynchronizer synchronizer(streamId, regionOffset, regionLength);
	std::vector<std::uint8_t> out;
	bool accepted = true;
	for (std::size_t start = 0; start < junk.size() && accepted; start += 1000U) {
		const std::size_t count = junk.size() - start < 1000U ? junk.size() - start : 1000U;
		accepted = synchronizer.Feed(std::span<const std::uint8_t>(junk.data() + start, count), out);
	}

	RING_STORE_TRUE(!accepted);
	RING_STORE_TRUE(synchronizer.Failed());
	RING_STORE_TRUE(!synchronizer.IsSynchronized());
	RING_STORE_TRUE(synchronizer.GetSkippedBytes() > staleLimit);
	RING_STORE_TRUE(synchronizer.GetError() == "more than 65536 bytes of stale data before the stream header");
	RING_STORE_EQ(out.size(), 0);
}


// 60000 stale bytes, under the limit, then a good header: the stream is found and its region bytes come out.
void TestAcceptsStaleBytesBelowLimit() {
	const std::vector<std::uint8_t> region = MakeRegion(100U);
	const std::vector<std::uint8_t> stream = Join(
		Join(MakeJunk(60000U), MakeHeader(streamId, regionOffset, 100U)),
		region);

	RingStoreTool::StreamSynchronizer synchronizer(streamId, regionOffset, 100U);
	std::vector<std::uint8_t> out;
	RING_STORE_TRUE(synchronizer.Feed(std::span<const std::uint8_t>(stream), out));
	RING_STORE_TRUE(synchronizer.IsSynchronized());
	RING_STORE_TRUE(!synchronizer.Failed());
	RING_STORE_EQ(synchronizer.GetSkippedBytes(), 60000U);
	RING_STORE_TRUE(out == region);
}


// Three stale bytes, then the header split at its byte 7: the first Feed holds the stale bytes and the first 7 header bytes, the second
// Feed holds the rest of the header and the region. The header is found across the two calls and the region comes out exactly.
void TestFindsHeaderSplitAcrossFeeds() {
	const std::vector<std::uint8_t> region = MakeRegion(regionLength);
	const std::vector<std::uint8_t> header = MakeHeader(streamId, regionOffset, regionLength);
	const std::vector<std::uint8_t> firstPart = Join(MakeJunk(3U), std::vector<std::uint8_t>(header.begin(), header.begin() + 7));
	const std::vector<std::uint8_t> secondPart = Join(std::vector<std::uint8_t>(header.begin() + 7, header.end()), region);

	RingStoreTool::StreamSynchronizer synchronizer(streamId, regionOffset, regionLength);
	std::vector<std::uint8_t> out;
	RING_STORE_TRUE(synchronizer.Feed(std::span<const std::uint8_t>(firstPart), out));
	RING_STORE_TRUE(!synchronizer.IsSynchronized());
	RING_STORE_TRUE(synchronizer.Feed(std::span<const std::uint8_t>(secondPart), out));
	RING_STORE_TRUE(synchronizer.IsSynchronized());
	RING_STORE_EQ(synchronizer.GetSkippedBytes(), 3U);
	RING_STORE_EQ(out.size(), regionLength);
	RING_STORE_TRUE(out == region);
}


// The device's stages of a stream that starts at a region offset other than zero, with a length that is not a multiple of 64. The first
// stage holds the header and the region bytes after it; every stage but the last is a whole number of packets; the flash reads follow each
// other with no gap and cover the region exactly.
void TestStagePiecesCoverTheStream() {
	constexpr std::uint32_t stageRegionOffset = 0x00012340U;
	constexpr std::uint32_t stageRegionLength = 20000U;
	constexpr std::size_t stageBytes = 8192U;
	constexpr std::size_t packetBytes = 64U;
	const std::size_t streamTotal = headerBytes + stageRegionLength;

	const RingStoreDownloadProtocol::StreamRun run { stageRegionOffset, stageRegionLength };
	std::size_t position = 0;
	std::size_t stageCount = 0;
	std::size_t flashBytesSum = 0;
	std::uint32_t expectedAddress = stageRegionOffset;
	while (position < streamTotal) {
		const std::size_t length = (streamTotal - position) < stageBytes ? (streamTotal - position) : stageBytes;
		std::array<RingStoreDownloadProtocol::StreamPiece, RingStoreDownloadProtocol::MaximumStreamPieces> pieces {};
		const std::size_t pieceCount = RingStoreDownloadProtocol::GetStreamPieces(&run, 1, position, length, pieces.data());
		RING_STORE_EQ(pieceCount, static_cast<std::size_t>(position == 0 ? 2U : 1U));
		RING_STORE_EQ(pieces[0].headerBytes, position == 0 ? headerBytes : static_cast<std::size_t>(0U));
		for (std::size_t index = 0; index < pieceCount; index++) {
			if (pieces[index].flashBytes == 0) {
				continue;
			}

			RING_STORE_EQ(pieces[index].flashAddress, expectedAddress);
			expectedAddress += static_cast<std::uint32_t>(pieces[index].flashBytes);
			flashBytesSum += pieces[index].flashBytes;
		}

		std::size_t pieceBytes = 0;
		for (std::size_t index = 0; index < pieceCount; index++) {
			pieceBytes += pieces[index].headerBytes + pieces[index].flashBytes;
		}

		RING_STORE_EQ(pieceBytes, length);
		if (position + length < streamTotal) {
			RING_STORE_EQ(length % packetBytes, static_cast<std::size_t>(0U));
		}

		position += length;
		stageCount++;
	}

	RING_STORE_EQ(stageCount, static_cast<std::size_t>(3U));
	RING_STORE_EQ(flashBytesSum, static_cast<std::size_t>(stageRegionLength));
}


}


int main() {
	TestSkipsStaleBytesBeforeHeader();
	TestSkipsHeaderOfAnotherStream();
	TestFailsAfterTooManyStaleBytes();
	TestAcceptsStaleBytesBelowLimit();
	TestFindsHeaderSplitAcrossFeeds();
	TestStagePiecesCoverTheStream();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreDownloadStream: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreDownloadStream: all checks passed\n");
	return 0;
}
