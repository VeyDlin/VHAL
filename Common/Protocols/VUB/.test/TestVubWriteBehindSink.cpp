#include "SimCheck.h"
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/WriteBehindSink.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

using namespace VUB;


// The write-behind decorator over a recording sink: each write that reaches the inner sink is recorded with its offset and length, so the checks
// can count the writes of the device. The sink keeps the bytes it was given in an image, which the checks compare with the pattern.


namespace {


constexpr uint32 WriteBehindStageBytes = 65536U;
constexpr uint32 PartBytes = 2048U;


uint8 PatternAt(uint32 at) {
	return static_cast<uint8>(at * 17U + 3U);
}


void FillPattern(std::span<uint8> bytes, uint32 at) {
	for (std::size_t index = 0; index < bytes.size(); index++) {
		bytes[index] = PatternAt(at + static_cast<uint32>(index));
	}
}


// True when the image holds the pattern from its start to its end.
bool ImageIsPattern(const std::vector<uint8>& image, std::size_t length) {
	for (std::size_t index = 0; index < length; index++) {
		if (image[index] != PatternAt(static_cast<uint32>(index))) {
			return false;
		}
	}

	return true;
}


class RecordingSink : public ISink {
public:
	explicit RecordingSink(std::size_t capacityBytes) :
		image(capacityBytes, 0)
	{
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		writeOffsets.push_back(offset);
		writeLengths.push_back(bytes.size());
		if (busyWrites > 0) {
			busyWrites--;
			return ResultStatus::busy;
		}

		if (failWrite != ResultStatus::ok) {
			return failWrite;
		}

		if (static_cast<std::size_t>(offset) + bytes.size() > image.size()) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			image[offset + index] = bytes[index];
		}

		return ResultStatus::ok;
	}


	ResultStatus ReadBack(uint32 offset, std::span<uint8> bytes) override {
		if (!supportsReadBack) {
			return ResultStatus::notSupported;
		}

		readBackCalls++;
		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = image[offset + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Commit() override {
		commitCalls++;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)crc;
		finishCalls++;
		finishResult = result;
		finishSize = size;
	}


	std::vector<uint8> image;
	std::vector<uint32> writeOffsets;
	std::vector<std::size_t> writeLengths;
	std::size_t busyWrites = 0;
	ResultStatus failWrite = ResultStatus::ok;
	bool supportsReadBack = true;
	std::size_t readBackCalls = 0;
	std::size_t commitCalls = 0;
	std::size_t finishCalls = 0;
	ResultStatus finishResult = ResultStatus::notAvailable;
	uint32 finishSize = 0;
};


// Sequential parts of 2048 bytes over 65536 + 65536 + 6144 bytes: the inner sink gets one write per stage, and the tail waits for Commit.
void TestSequentialPartsWriteOncePerStage() {
	constexpr std::size_t total = 2U * WriteBehindStageBytes + 6144U;
	RecordingSink inner(total);
	std::array<uint8, WriteBehindStageBytes> stage{};
	WriteBehindSink behind(inner, stage);
	std::array<uint8, PartBytes> part{};
	for (uint32 offset = 0; offset < total; offset += PartBytes) {
		FillPattern(part, offset);
		SIM_EXPECT(behind.Write(offset, part) == ResultStatus::ok);
	}

	SIM_EXPECT(inner.writeLengths.size() == 2U);
	SIM_EXPECT(inner.writeOffsets[0] == 0U);
	SIM_EXPECT(inner.writeOffsets[1] == WriteBehindStageBytes);
	SIM_EXPECT(inner.writeLengths[0] == WriteBehindStageBytes);
	SIM_EXPECT(inner.writeLengths[1] == WriteBehindStageBytes);
	SIM_EXPECT(behind.Commit() == ResultStatus::ok);
	SIM_EXPECT(inner.writeLengths.size() == 3U);
	SIM_EXPECT(inner.writeOffsets[2] == 2U * WriteBehindStageBytes);
	SIM_EXPECT(inner.writeLengths[2] == 6144U);
	SIM_EXPECT(ImageIsPattern(inner.image, total));
}


// The run that is not full is written by Commit, and by nothing before it.
void TestCommitFlushesTheTail() {
	RecordingSink inner(3U * PartBytes);
	std::array<uint8, WriteBehindStageBytes> stage{};
	WriteBehindSink behind(inner, stage);
	std::array<uint8, PartBytes> part{};
	for (uint32 offset = 0; offset < 3U * PartBytes; offset += PartBytes) {
		FillPattern(part, offset);
		SIM_EXPECT(behind.Write(offset, part) == ResultStatus::ok);
	}

	SIM_EXPECT(inner.writeLengths.empty());
	SIM_EXPECT(behind.Commit() == ResultStatus::ok);
	SIM_EXPECT(inner.commitCalls == 1U);
	SIM_EXPECT(inner.writeLengths.size() == 1U);
	SIM_EXPECT(inner.writeOffsets[0] == 0U);
	SIM_EXPECT(inner.writeLengths[0] == 3U * PartBytes);
	SIM_EXPECT(ImageIsPattern(inner.image, 3U * PartBytes));
}


// A write that does not start at the end of the run flushes the run first, and starts a new run at its own offset.
void TestNonContiguousWriteFlushesFirst() {
	RecordingSink inner(20000);
	std::array<uint8, WriteBehindStageBytes> stage{};
	WriteBehindSink behind(inner, stage);
	std::array<uint8, PartBytes> part{};
	FillPattern(part, 0);
	SIM_EXPECT(behind.Write(0, part) == ResultStatus::ok);
	FillPattern(part, 10000U);
	SIM_EXPECT(behind.Write(10000U, part) == ResultStatus::ok);
	SIM_EXPECT(inner.writeLengths.size() == 1U);
	SIM_EXPECT(inner.writeOffsets[0] == 0U);
	SIM_EXPECT(inner.writeLengths[0] == PartBytes);
	SIM_EXPECT(behind.Commit() == ResultStatus::ok);
	SIM_EXPECT(inner.writeLengths.size() == 2U);
	SIM_EXPECT(inner.writeOffsets[1] == 10000U);
}


// A read back over the run flushes the run first, so the inner sink holds the bytes it reads. A read back past the run flushes nothing.
void TestReadBackOverRunFlushesFirst() {
	RecordingSink inner(16384);
	std::array<uint8, WriteBehindStageBytes> stage{};
	WriteBehindSink behind(inner, stage);
	std::array<uint8, PartBytes> part{};
	FillPattern(part, 0);
	SIM_EXPECT(behind.Write(0, part) == ResultStatus::ok);
	std::array<uint8, 16> probe{};
	SIM_EXPECT(behind.ReadBack(0, probe) == ResultStatus::ok);
	SIM_EXPECT(inner.writeLengths.size() == 1U);
	SIM_EXPECT(inner.readBackCalls == 1U);
	bool same = true;
	for (std::size_t index = 0; index < probe.size(); index++) {
		same = same && probe[index] == PatternAt(static_cast<uint32>(index));
	}

	SIM_EXPECT(same);
	SIM_EXPECT(behind.ReadBack(8192U, probe) == ResultStatus::ok);
	SIM_EXPECT(inner.writeLengths.size() == 1U);
	SIM_EXPECT(inner.readBackCalls == 2U);
}


// The probe of a transfer that reads back, ReadBack of an empty span, answers notSupported from a sink that has no read back, as it does without
// the decorator. The probe is forwarded, so the decorator does not hide the sink's answer.
void TestReadBackProbeIsForwarded() {
	RecordingSink without(64);
	without.supportsReadBack = false;
	std::array<uint8, WriteBehindStageBytes> stage{};
	WriteBehindSink behindWithout(without, stage);
	SIM_EXPECT(behindWithout.ReadBack(0, std::span<uint8>()) == ResultStatus::notSupported);

	RecordingSink with(64);
	WriteBehindSink behindWith(with, stage);
	SIM_EXPECT(behindWith.ReadBack(0, std::span<uint8>()) == ResultStatus::ok);
}


// A flush that fails returns its error from the call that triggered it: here the write that fills the stage.
void TestFlushErrorIsReturned() {
	RecordingSink inner(WriteBehindStageBytes);
	inner.failWrite = ResultStatus::writeError;
	std::array<uint8, PartBytes * 32U> stage{};
	WriteBehindSink behind(inner, stage);
	std::array<uint8, PartBytes> part{};
	for (uint32 index = 0; index < 31U; index++) {
		FillPattern(part, index * PartBytes);
		SIM_EXPECT(behind.Write(index * PartBytes, part) == ResultStatus::ok);
	}

	FillPattern(part, 31U * PartBytes);
	SIM_EXPECT(behind.Write(31U * PartBytes, part) == ResultStatus::writeError);
	SIM_EXPECT(inner.writeLengths.size() == 1U);
}


// A busy flush keeps the run, and returns busy: the write that filled the stage is answered busy, and the next Commit writes the run.
void TestBusyFlushKeepsTheRun() {
	RecordingSink inner(WriteBehindStageBytes);
	inner.busyWrites = 1;
	std::array<uint8, PartBytes * 32U> stage{};
	WriteBehindSink behind(inner, stage);
	std::array<uint8, PartBytes> part{};
	for (uint32 index = 0; index < 31U; index++) {
		FillPattern(part, index * PartBytes);
		SIM_EXPECT(behind.Write(index * PartBytes, part) == ResultStatus::ok);
	}

	FillPattern(part, 31U * PartBytes);
	SIM_EXPECT(behind.Write(31U * PartBytes, part) == ResultStatus::busy);
	SIM_EXPECT(behind.Commit() == ResultStatus::ok);
	SIM_EXPECT(inner.writeLengths.size() == 2U);
	SIM_EXPECT(inner.writeOffsets[1] == 0U);
	SIM_EXPECT(inner.writeLengths[1] == WriteBehindStageBytes);
	SIM_EXPECT(ImageIsPattern(inner.image, WriteBehindStageBytes));
}


// Finish writes the run first, best effort, and then gives the inner sink its result, the size and the CRC.
void TestFinishFlushes() {
	RecordingSink inner(3U * PartBytes);
	std::array<uint8, WriteBehindStageBytes> stage{};
	WriteBehindSink behind(inner, stage);
	std::array<uint8, PartBytes> part{};
	for (uint32 offset = 0; offset < 3U * PartBytes; offset += PartBytes) {
		FillPattern(part, offset);
		SIM_EXPECT(behind.Write(offset, part) == ResultStatus::ok);
	}

	behind.Finish(ResultStatus::ok, 3U * PartBytes, Result<uint32>(ResultStatus::notSupported));
	SIM_EXPECT(inner.writeLengths.size() == 1U);
	SIM_EXPECT(inner.writeLengths[0] == 3U * PartBytes);
	SIM_EXPECT(inner.finishCalls == 1U);
	SIM_EXPECT(inner.finishResult == ResultStatus::ok);
	SIM_EXPECT(inner.finishSize == 3U * PartBytes);
	SIM_EXPECT(ImageIsPattern(inner.image, 3U * PartBytes));
}


// A write longer than the stage flushes the run, and then goes straight to the inner sink.
void TestWriteLongerThanStageGoesDirect() {
	RecordingSink inner(10240);
	std::array<uint8, 4096> stage{};
	WriteBehindSink behind(inner, stage);
	std::array<uint8, PartBytes> part{};
	FillPattern(part, 0);
	SIM_EXPECT(behind.Write(0, part) == ResultStatus::ok);
	std::array<uint8, 8192> whole{};
	FillPattern(whole, PartBytes);
	SIM_EXPECT(behind.Write(PartBytes, whole) == ResultStatus::ok);
	SIM_EXPECT(inner.writeOffsets.size() == 2U);
	SIM_EXPECT(inner.writeOffsets[0] == 0U);
	SIM_EXPECT(inner.writeLengths[0] == PartBytes);
	SIM_EXPECT(inner.writeOffsets[1] == PartBytes);
	SIM_EXPECT(inner.writeLengths[1] == 8192U);
}


}


int main() {
	TestSequentialPartsWriteOncePerStage();
	TestCommitFlushesTheTail();
	TestNonContiguousWriteFlushesFirst();
	TestReadBackOverRunFlushesFirst();
	TestReadBackProbeIsForwarded();
	TestFlushErrorIsReturned();
	TestBusyFlushKeepsTheRun();
	TestFinishFlushes();
	TestWriteLongerThanStageGoesDirect();
	return SimFinish("TestVubWriteBehindSink");
}
