#include <VHAL.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <span>
#include <vector>

// The span form of the singleWriter ring: a bulk Push of bytes that wraps the end of the storage, a full and an empty ring, and the
// ContiguousRun of the oldest elements, which is the run up to the end of the storage. A run is read in place and removed with Drop.
// The random case runs the ring against a deque with a fixed seed.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRingBufferSpans.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define RS_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


using SpanRing = RingBuffer<uint8, 8, Memory::Inside, RingAccess::singleWriter>;


// Takes every held element out in runs, in the order the runs come, and returns them as one sequence.
std::vector<uint8> DrainByRuns(SpanRing& ring) {
	std::vector<uint8> taken;
	for (;;) {
		std::span<const uint8> run = ring.ContiguousRun();
		if (run.empty()) {
			break;
		}

		taken.insert(taken.end(), run.begin(), run.end());
		RS_EQ(ring.Drop(static_cast<uint16>(run.size())), run.size());
	}

	return taken;
}


void TestPushWrapsAndRunsSplit() {
	SpanRing ring;
	const std::array<uint8, 6> first = {1, 2, 3, 4, 5, 6};
	RS_EQ(ring.Push(std::span<const uint8>(first)), 6);
	RS_EQ(ring.Drop(4), 4);

	const std::array<uint8, 6> second = {7, 8, 9, 10, 11, 12};
	RS_EQ(ring.Push(std::span<const uint8>(second)), 6);
	RS_EQ(ring.Size(), 8);

	std::span<const uint8> run = ring.ContiguousRun();
	RS_EQ(run.size(), 5);
	RS_EQ(run[0], 5);
	RS_EQ(ring.Drop(static_cast<uint16>(run.size())), 5);

	run = ring.ContiguousRun();
	RS_EQ(run.size(), 3);
	RS_EQ(run[0], 10);
	RS_EQ(run[2], 12);
	RS_EQ(ring.Drop(3), 3);
	RS_EQ(ring.Size(), 0);
}


void TestFullRing() {
	SpanRing ring;
	const std::array<uint8, 10> input = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
	RS_EQ(ring.Push(std::span<const uint8>(input)), 8);
	RS_EQ(ring.Size(), 8);
	RS_EQ(ring.Push(std::span<const uint8>(input)), 0);
	RS_EQ(ring.Size(), 8);
	RS_EQ(ring.ContiguousRun().size(), 8);

	std::span<const uint8> run = ring.ContiguousRun();
	RS_EQ(run[7], 8);
}


void TestEmptyRing() {
	SpanRing ring;
	RS_EQ(ring.ContiguousRun().size(), 0);
	RS_EQ(ring.Drop(1), 0);
	const std::array<uint8, 1> one = {9};
	RS_EQ(ring.Push(std::span<const uint8>(one.data(), 0)), 0);
	RS_EQ(ring.Size(), 0);
	RS_EQ(ring.Push(std::span<const uint8>(one)), 1);
	RS_EQ(ring.ContiguousRun().size(), 1);
	RS_EQ(ring.ContiguousRun()[0], 9);
}


void TestPartialPush() {
	SpanRing ring;
	const std::array<uint8, 5> held = {1, 2, 3, 4, 5};
	RS_EQ(ring.Push(std::span<const uint8>(held)), 5);
	const std::array<uint8, 9> more = {6, 7, 8, 9, 10, 11, 12, 13, 14};
	RS_EQ(ring.Push(std::span<const uint8>(more)), 3);
	const std::vector<uint8> expected = {1, 2, 3, 4, 5, 6, 7, 8};
	const std::vector<uint8> taken = DrainByRuns(ring);
	RS_EQ(taken.size(), expected.size());
	for (std::size_t index = 0; index < expected.size() && index < taken.size(); index++) {
		RS_EQ(taken[index], expected[index]);
	}
}


// A random sequence of bulk pushes and run drains, against a deque that holds the same elements. Each drain takes a run of the
// model's front, and the run's elements must be the model's oldest ones.
void TestRandomAgainstModel() {
	uint32 state = 0x2545F491U;
	SpanRing ring;
	std::deque<uint8> model;
	uint8 counter = 0;
	for (std::size_t step = 0; step < 4000; step++) {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		std::size_t choice = state % 3;
		if (choice < 2) {
			std::array<uint8, 12> input{};
			std::size_t count = (state >> 8) % 13;
			for (std::size_t index = 0; index < count; index++) {
				input[index] = counter;
				counter = static_cast<uint8>(counter + 1);
			}

			std::size_t room = 8 - model.size();
			std::size_t expectedPushed = count < room ? count : room;
			RS_EQ(ring.Push(std::span<const uint8>(input.data(), count)), expectedPushed);
			for (std::size_t index = 0; index < expectedPushed; index++) {
				model.push_back(input[index]);
			}
		} else {
			std::span<const uint8> run = ring.ContiguousRun();
			RS_EQ(run.size() <= model.size(), true);
			for (std::size_t index = 0; index < run.size() && index < model.size(); index++) {
				RS_EQ(run[index], model[index]);
			}

			std::size_t drop = run.empty() ? 0 : (state >> 4) % (run.size() + 1);
			RS_EQ(ring.Drop(static_cast<uint16>(drop)), drop);
			for (std::size_t index = 0; index < drop; index++) {
				model.pop_front();
			}
		}

		RS_EQ(ring.Size(), model.size());
	}
}


}


int main() {
	TestPushWrapsAndRunsSplit();
	TestFullRing();
	TestEmptyRing();
	TestPartialPush();
	TestRandomAgainstModel();

	if (failureCount == 0) {
		std::printf("TestRingBufferSpans: all checks passed\n");
		return 0;
	}

	std::printf("TestRingBufferSpans: %d check(s) failed\n", failureCount);
	return 1;
}
