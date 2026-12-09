#include <VHAL.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <span>

// The run copies of a locked ring, at every position of the read slot: the span Push and Pop, and PeekMultiple at every offset and
// count. Each case starts with the read slot moved to a lead position, so a copy that wraps the end of the storage is covered at every
// place it can wrap. A deque holds the same elements as the ring and gives the expected values.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRingRuns.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define RR_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint16 ringSize = 16;
constexpr uint8 guardByte = 0xEEU;

using LockedRing = RingBuffer<uint8, ringSize>;


// Moves the read slot to lead by pushing and dropping lead elements, so the next element is at slot lead.
void MoveReadSlot(LockedRing& ring, uint16 lead) {
	for (uint16 index = 0; index < lead; index++) {
		RR_EQ(ring.Push(static_cast<uint8>(index)), ResultStatus::ok);
		RR_EQ(ring.Drop(1), 1);
	}
}


// Fills the ring with held elements that differ from one another and from the lead, and mirrors them in model.
void FillRing(LockedRing& ring, std::deque<uint8>& model, uint16 held, uint16 lead) {
	for (uint16 index = 0; index < held; index++) {
		const uint8 value = static_cast<uint8>(lead * 7U + index * 3U + 1U);
		RR_EQ(ring.Push(value), ResultStatus::ok);
		model.push_back(value);
	}
}


void TestPeekMultipleAtEveryWrap() {
	for (uint16 lead = 0; lead < ringSize; lead++) {
		for (uint16 held = 0; held <= ringSize; held++) {
			LockedRing ring;
			MoveReadSlot(ring, lead);
			std::deque<uint8> model;
			FillRing(ring, model, held, lead);

			for (uint16 offset = 0; offset <= held + 1; offset++) {
				for (uint16 count = 0; count <= ringSize + 1; count++) {
					std::array<uint8, ringSize + 2> out{};
					out.fill(guardByte);

					const uint16 expectedCount = offset >= held ? 0 : static_cast<uint16>(held - offset < count ? held - offset : count);
					const uint16 peeked = ring.PeekMultiple(out.data(), count, offset);
					RR_EQ(peeked, expectedCount);
					for (uint16 index = 0; index < peeked; index++) {
						RR_EQ(out[index], model[offset + index]);
					}
					for (uint16 index = peeked; index < out.size(); index++) {
						RR_EQ(out[index], guardByte);
					}
				}
			}

			RR_EQ(ring.Size(), held);
		}
	}
}


void TestSpanPushAndPopAtEveryWrap() {
	for (uint16 lead = 0; lead < ringSize; lead++) {
		LockedRing ring;
		MoveReadSlot(ring, lead);
		std::deque<uint8> model;

		for (uint16 round = 0; round < 12; round++) {
			const uint16 pushLength = static_cast<uint16>((round * 5U + lead) % (ringSize + 1U));
			std::array<uint8, ringSize> input{};
			for (uint16 index = 0; index < pushLength; index++) {
				input[index] = static_cast<uint8>(round * 31U + index * 7U + 2U);
			}

			const uint16 freeSpace = static_cast<uint16>(ringSize - model.size());
			const uint16 expectedPushed = pushLength < freeSpace ? pushLength : freeSpace;
			const uint16 pushed = ring.Push(std::span<const uint8>(input.data(), pushLength));
			RR_EQ(pushed, expectedPushed);
			for (uint16 index = 0; index < pushed; index++) {
				model.push_back(input[index]);
			}

			const uint16 popLength = static_cast<uint16>((round * 3U + lead + 1U) % (ringSize + 1U));
			std::array<uint8, ringSize> taken{};
			taken.fill(guardByte);
			const uint16 popped = ring.Pop(std::span<uint8>(taken.data(), popLength));
			const uint16 expectedPopped = popLength < model.size() ? popLength : static_cast<uint16>(model.size());
			RR_EQ(popped, expectedPopped);
			for (uint16 index = 0; index < popped; index++) {
				RR_EQ(taken[index], model.front());
				model.pop_front();
			}
			for (uint16 index = popped; index < popLength; index++) {
				RR_EQ(taken[index], guardByte);
			}
			RR_EQ(ring.Size(), model.size());
		}
	}
}


}


int main() {
	TestPeekMultipleAtEveryWrap();
	TestSpanPushAndPopAtEveryWrap();

	if (failureCount == 0) {
		std::printf("TestRingRuns: all checks passed\n");
		return 0;
	}

	std::printf("TestRingRuns: %d check(s) failed\n", failureCount);
	return 1;
}
