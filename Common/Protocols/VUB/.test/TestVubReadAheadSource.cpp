#include "SimCheck.h"
#include <Protocols/VUB/Requests/ReadAheadSource.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

using namespace VUB;


// The read-ahead decorator over a counting source: each read of the inner source is recorded with its offset and length, so the checks can count
// the reads that reach the device. The source's bytes are a pattern of the offset, so a copy from the wrong place is seen in the bytes.


namespace {


constexpr uint32 ReadAheadStageBytes = 65536U;
constexpr uint32 PartBytes = 2048U;


uint8 PatternAt(uint32 at) {
	return static_cast<uint8>(at * 31U + 5U);
}


class CountingSource : public ISource {
public:
	explicit CountingSource(uint32 totalBytes) :
		sizeBytes(totalBytes)
	{
	}


	uint32 Size() const override {
		return sizeBytes;
	}


	uint32 Tag() const override {
		return 7U;
	}


	Result<uint32> Crc32() const override {
		return Result<uint32>(0xCAFEBABEU);
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		readOffsets.push_back(offset);
		readLengths.push_back(bytes.size());
		if (busyNext > 0) {
			busyNext--;
			return ResultStatus::busy;
		}

		if (failNext != ResultStatus::ok) {
			ResultStatus failure = failNext;
			failNext = ResultStatus::ok;
			return failure;
		}

		if (offset > sizeBytes || bytes.size() > static_cast<std::size_t>(sizeBytes - offset)) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = PatternAt(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}


	uint32 sizeBytes;
	std::vector<uint32> readOffsets;
	std::vector<std::size_t> readLengths;
	std::size_t busyNext = 0;
	ResultStatus failNext = ResultStatus::ok;
};


// The bytes of a range of the pattern, for the checks of the copies.
bool SameAsPattern(std::span<const uint8> bytes, uint32 at) {
	for (std::size_t index = 0; index < bytes.size(); index++) {
		if (bytes[index] != PatternAt(at + static_cast<uint32>(index))) {
			return false;
		}
	}

	return true;
}


// Sequential parts of 2048 bytes over 65536 + 65536 + 6144 bytes: the stage is filled once per 32 parts, and the last fill is the shorter stage.
void TestSequentialPartsFillTheStageOnce() {
	CountingSource source(2U * ReadAheadStageBytes + 6144U);
	std::array<uint8, ReadAheadStageBytes> stage{};
	ReadAheadSource readAhead(source, stage);
	std::array<uint8, PartBytes> part{};
	bool allSame = true;
	for (uint32 offset = 0; offset < source.sizeBytes; offset += PartBytes) {
		SIM_EXPECT(readAhead.Read(offset, part) == ResultStatus::ok);
		allSame = allSame && SameAsPattern(part, offset);
	}

	SIM_EXPECT(allSame);
	SIM_EXPECT(source.readLengths.size() == 3U);
	SIM_EXPECT(source.readOffsets[0] == 0U);
	SIM_EXPECT(source.readOffsets[1] == ReadAheadStageBytes);
	SIM_EXPECT(source.readOffsets[2] == 2U * ReadAheadStageBytes);
	SIM_EXPECT(source.readLengths[0] == ReadAheadStageBytes);
	SIM_EXPECT(source.readLengths[1] == ReadAheadStageBytes);
	SIM_EXPECT(source.readLengths[2] == 6144U);
}


// A read longer than the stage goes straight to the inner source, into the caller's span, and the stage is not used for it.
void TestReadLongerThanStageGoesDirect() {
	CountingSource source(ReadAheadStageBytes + 4096U);
	std::array<uint8, 4096> stage{};
	ReadAheadSource readAhead(source, stage);
	std::array<uint8, ReadAheadStageBytes + 4096U> whole{};
	SIM_EXPECT(readAhead.Read(0, whole) == ResultStatus::ok);
	SIM_EXPECT(SameAsPattern(whole, 0));
	SIM_EXPECT(source.readLengths.size() == 1U);
	SIM_EXPECT(source.readLengths[0] == whole.size());
}


// A busy of the inner source is returned as busy, and the stage stays invalid: the next call asks the inner source again and succeeds.
void TestBusyIsForwardedThenSucceeds() {
	CountingSource source(ReadAheadStageBytes);
	std::array<uint8, ReadAheadStageBytes> stage{};
	ReadAheadSource readAhead(source, stage);
	std::array<uint8, PartBytes> part{};
	source.busyNext = 1;
	SIM_EXPECT(readAhead.Read(0, part) == ResultStatus::busy);
	SIM_EXPECT(readAhead.Read(0, part) == ResultStatus::ok);
	SIM_EXPECT(SameAsPattern(part, 0));
	SIM_EXPECT(source.readLengths.size() == 2U);
}


// An error of the inner source is returned as it is, and it invalidates the stage: a read inside the old range asks the inner source again.
void TestErrorInvalidatesStage() {
	CountingSource source(2U * ReadAheadStageBytes);
	std::array<uint8, ReadAheadStageBytes> stage{};
	ReadAheadSource readAhead(source, stage);
	std::array<uint8, PartBytes> part{};
	SIM_EXPECT(readAhead.Read(0, part) == ResultStatus::ok);
	SIM_EXPECT(source.readLengths.size() == 1U);
	// The read at 0 is a hit, so the failing read is a miss, past the staged range: its refill fails and the old range is gone.
	source.failNext = ResultStatus::readError;
	SIM_EXPECT(readAhead.Read(ReadAheadStageBytes, part) == ResultStatus::readError);
	SIM_EXPECT(source.readLengths.size() == 2U);
	SIM_EXPECT(readAhead.Read(0, part) == ResultStatus::ok);
	SIM_EXPECT(SameAsPattern(part, 0));
	SIM_EXPECT(source.readLengths.size() == 3U);
}


// Random reads refill the stage at their own offset, so a read outside the staged range is a miss, wherever the stage was last filled.
void TestRandomAccessRefills() {
	CountingSource source(4U * ReadAheadStageBytes);
	std::array<uint8, ReadAheadStageBytes> stage{};
	ReadAheadSource readAhead(source, stage);
	std::array<uint8, PartBytes> part{};
	SIM_EXPECT(readAhead.Read(0, part) == ResultStatus::ok);
	SIM_EXPECT(readAhead.Read(100000U, part) == ResultStatus::ok);
	SIM_EXPECT(SameAsPattern(part, 100000U));
	SIM_EXPECT(readAhead.Read(2048U, part) == ResultStatus::ok);
	SIM_EXPECT(SameAsPattern(part, 2048U));
	SIM_EXPECT(source.readOffsets.size() == 3U);
	SIM_EXPECT(source.readOffsets[1] == 100000U);
	SIM_EXPECT(source.readOffsets[2] == 2048U);
}


// The 32-byte reads of the CRC catch-up walk the data from the cursor to its end: all of them are served from one fill of the stage.
void TestCatchUpReadsAreOneFill() {
	CountingSource source(ReadAheadStageBytes);
	std::array<uint8, ReadAheadStageBytes> stage{};
	ReadAheadSource readAhead(source, stage);
	std::array<uint8, 32> chunk{};
	bool allSame = true;
	for (uint32 offset = 0; offset < ReadAheadStageBytes; offset += 32U) {
		SIM_EXPECT(readAhead.Read(offset, chunk) == ResultStatus::ok);
		allSame = allSame && SameAsPattern(chunk, offset);
	}

	SIM_EXPECT(allSame);
	SIM_EXPECT(source.readLengths.size() == 1U);
	SIM_EXPECT(source.readLengths[0] == ReadAheadStageBytes);
}


// Size and Tag are the inner source's, and so is Crc32.
void TestMetadataIsForwarded() {
	CountingSource source(12345U);
	std::array<uint8, PartBytes> stage{};
	ReadAheadSource readAhead(source, stage);
	SIM_EXPECT(readAhead.Size() == 12345U);
	SIM_EXPECT(readAhead.Tag() == 7U);
	SIM_EXPECT(readAhead.Crc32().IsOk());
	SIM_EXPECT(readAhead.Crc32().Value() == 0xCAFEBABEU);
}


// A read past the end of the source is outOfRange, as MemorySource answers it, and the inner source is not read.
void TestReadPastEndIsOutOfRange() {
	CountingSource source(4096U);
	std::array<uint8, PartBytes> stage{};
	ReadAheadSource readAhead(source, stage);
	std::array<uint8, PartBytes> part{};
	SIM_EXPECT(readAhead.Read(4096U, part) == ResultStatus::outOfRange);
	SIM_EXPECT(readAhead.Read(4097U, std::span<uint8>()) == ResultStatus::outOfRange);
	SIM_EXPECT(source.readLengths.empty());
}


}


// Invalidate drops the staged range, so a read of it asks the inner source again: a caller whose inner data changed uses it.
void TestInvalidateDropsTheStage() {
	CountingSource source(ReadAheadStageBytes);
	std::array<uint8, ReadAheadStageBytes> stage{};
	ReadAheadSource readAhead(source, stage);
	std::array<uint8, PartBytes> part{};
	SIM_EXPECT(readAhead.Read(0, part) == ResultStatus::ok);
	readAhead.Invalidate();
	SIM_EXPECT(readAhead.Read(0, part) == ResultStatus::ok);
	SIM_EXPECT(SameAsPattern(part, 0));
	SIM_EXPECT(source.readLengths.size() == 2U);
}


int main() {
	TestSequentialPartsFillTheStageOnce();
	TestReadLongerThanStageGoesDirect();
	TestBusyIsForwardedThenSucceeds();
	TestErrorInvalidatesStage();
	TestRandomAccessRefills();
	TestCatchUpReadsAreOneFill();
	TestMetadataIsForwarded();
	TestReadPastEndIsOutOfRange();
	TestInvalidateDropsTheStage();
	return SimFinish("TestVubReadAheadSource");
}
