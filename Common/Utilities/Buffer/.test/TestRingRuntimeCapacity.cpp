#include <VHAL.h>
#include <VhalCheck.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <random>
#include <span>
#include <vector>

// Host tests of the run-time capacity form of RingBuffer: a locked or callerLocked ring of External memory whose capacity is the length of
// its span. The tests check the capacity, the ends of the range 1 to 65535, Rebind, the not-ready state, and that the run-time form
// behaves as the fixed form of the same capacity, step by step over a seeded sequence of operations.


namespace {


constexpr uint32 maxRuntimeCapacity = 65535U;

using RuntimeRing = RingBuffer<uint8, CapacityFromSpan, Memory::External>;
using RuntimeMarkRing = RingBuffer<uint8, CapacityFromSpan, Memory::External, RingAccess::locked, RingMarks::transactional>;

// The memory of the largest ring, and of the span that is one too large.
std::array<uint8, maxRuntimeCapacity> largestMemory = {};
std::array<uint8, maxRuntimeCapacity + 1U> tooLargeMemory = {};


void TestSpanSetsTheCapacity() {
	std::array<uint8, 7> memory = {};
	RuntimeRing ring{std::span<uint8>(memory)};
	VHAL_CHECK(ring.Ready());
	VHAL_CHECK_EQ(ring.MaxSize(), 7);

	for (uint8 value = 1; value <= 7; value++) {
		VHAL_CHECK_EQ(ring.Push(value), ResultStatus::ok);
	}

	VHAL_CHECK_EQ(ring.Push(uint8{8}), ResultStatus::filled);
	VHAL_CHECK_EQ(ring.Size(), 7);
	VHAL_CHECK_EQ(memory[6], 7);
}


void TestCapacityOneAndMaximum() {
	std::array<uint8, 1> one = {};
	RuntimeRing oneRing{std::span<uint8>(one)};
	VHAL_CHECK(oneRing.Ready());
	VHAL_CHECK_EQ(oneRing.MaxSize(), 1);
	VHAL_CHECK_EQ(oneRing.Push(uint8{5}), ResultStatus::ok);
	VHAL_CHECK_EQ(oneRing.Push(uint8{6}), ResultStatus::filled);
	VHAL_CHECK(oneRing.IsFull());

	uint8 value = 0;
	VHAL_CHECK(oneRing.TryPop(value));
	VHAL_CHECK_EQ(value, 5);
	VHAL_CHECK_EQ(oneRing.Push(uint8{7}), ResultStatus::ok);
	VHAL_CHECK(oneRing.TryPop(value));
	VHAL_CHECK_EQ(value, 7);
	VHAL_CHECK(!oneRing.TryPop(value));
	VHAL_CHECK(oneRing.IsEmpty());

	RuntimeRing maximumRing{std::span<uint8>(largestMemory)};
	VHAL_CHECK(maximumRing.Ready());
	VHAL_CHECK_EQ(maximumRing.MaxSize(), maxRuntimeCapacity);

	std::vector<uint8> input(maxRuntimeCapacity);
	for (std::size_t index = 0; index < input.size(); index++) {
		input[index] = static_cast<uint8>(index * 7U + 3U);
	}

	VHAL_CHECK_EQ(maximumRing.Push(std::span<const uint8>(input)), maxRuntimeCapacity);
	VHAL_CHECK_EQ(maximumRing.Size(), maxRuntimeCapacity);
	VHAL_CHECK(maximumRing.IsFull());
	VHAL_CHECK_EQ(maximumRing.Push(uint8{1}), ResultStatus::filled);

	// The read slot moves to 1, so the next write lands on slot 0: the copy wraps the end of the storage.
	VHAL_CHECK(maximumRing.TryPop(value));
	VHAL_CHECK_EQ(value, input[0]);
	VHAL_CHECK_EQ(maximumRing.Push(uint8{0xABU}), ResultStatus::ok);

	// The held elements are input[1..65534] and then 0xAB. Peek from offset 65500 reads the last 35, and the copy wraps the storage.
	std::vector<uint8> peeked(100, 0);
	VHAL_CHECK_EQ(maximumRing.PeekMultiple(peeked.data(), 100, 65500), 35);
	for (std::size_t index = 0; index < 34; index++) {
		VHAL_CHECK_EQ(peeked[index], input[65501U + index]);
	}
	VHAL_CHECK_EQ(peeked[34], 0xABU);

	std::vector<uint8> out(maxRuntimeCapacity, 0);
	VHAL_CHECK_EQ(maximumRing.Pop(std::span<uint8>(out)), maxRuntimeCapacity);
	for (std::size_t index = 0; index + 1U < maxRuntimeCapacity; index++) {
		VHAL_CHECK_EQ(out[index], input[index + 1U]);
	}
	VHAL_CHECK_EQ(out[maxRuntimeCapacity - 1U], 0xABU);
	VHAL_CHECK_EQ(maximumRing.Size(), 0);
	VHAL_CHECK_EQ(maximumRing.Push(uint8{2}), ResultStatus::ok);
	VHAL_CHECK_EQ(maximumRing.Drop(5), 1);
}


void TestRebind() {
	std::array<uint8, 4> first = {};
	std::array<uint8, 6> second = {};
	RuntimeMarkRing ring{std::span<uint8>(first)};

	// The read index moves off slot 0, so the first write after Rebind proves that the index starts at 0.
	VHAL_CHECK_EQ(ring.Push(uint8{1}), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.Drop(1), 1);
	VHAL_CHECK_EQ(ring.Push(uint8{2}), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.Rebind(std::span<uint8>(second)), ResultStatus::busy);
	VHAL_CHECK_EQ(ring.MaxSize(), 4);
	VHAL_CHECK_EQ(ring.Drop(1), 1);

	VHAL_CHECK_EQ(ring.Push(uint8{3}), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.MarkRead(1), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.Rebind(std::span<uint8>(second)), ResultStatus::busy);
	ring.CommitReads();

	VHAL_CHECK_EQ(ring.Rebind(std::span<uint8>(tooLargeMemory)), ResultStatus::invalidParameter);
	VHAL_CHECK(ring.Ready());
	VHAL_CHECK_EQ(ring.MaxSize(), 4);

	VHAL_CHECK_EQ(ring.Rebind(std::span<uint8>(second)), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.MaxSize(), 6);
	VHAL_CHECK_EQ(ring.Push(uint8{9}), ResultStatus::ok);
	VHAL_CHECK_EQ(second[0], 9);
	VHAL_CHECK_EQ(ring.Size(), 1);

	VHAL_CHECK_EQ(ring.Drop(1), 1);
	VHAL_CHECK_EQ(ring.Rebind(std::span<uint8>()), ResultStatus::ok);
	VHAL_CHECK(!ring.Ready());
	VHAL_CHECK_EQ(ring.MaxSize(), 0);

	VHAL_CHECK_EQ(ring.Rebind(std::span<uint8>(second)), ResultStatus::ok);
	VHAL_CHECK(ring.Ready());
	VHAL_CHECK_EQ(ring.Push(uint8{10}), ResultStatus::ok);
	VHAL_CHECK_EQ(second[0], 10);
}


void TestNotReady() {
	RuntimeRing empty{std::span<uint8>()};
	VHAL_CHECK(!empty.Ready());
	VHAL_CHECK_EQ(empty.MaxSize(), 0);
	VHAL_CHECK(!empty.IsFull());
	VHAL_CHECK(empty.IsEmpty());

	std::array<uint8, 3> input = {1, 2, 3};
	std::array<uint8, 3> out = {};
	uint8 value = 0;
	VHAL_CHECK_EQ(empty.Push(uint8{1}), ResultStatus::notReady);
	VHAL_CHECK(!empty.TryPush(uint8{1}));
	VHAL_CHECK_EQ(empty.Push(std::span<const uint8>(input)), 0);
	VHAL_CHECK_EQ(empty.Size(), 0);
	VHAL_CHECK(!empty.TryPop(value));
	VHAL_CHECK_EQ(empty.Pop(std::span<uint8>(out)), 0);
	VHAL_CHECK_EQ(empty.WriteAhead(0, std::span<const uint8>(input)), 0);
	VHAL_CHECK_EQ(empty.PublishAhead(3), 0);
	VHAL_CHECK_EQ(empty.Size(), 0);

	RuntimeRing tooLarge{std::span<uint8>(tooLargeMemory)};
	VHAL_CHECK(!tooLarge.Ready());
	VHAL_CHECK_EQ(tooLarge.Push(uint8{1}), ResultStatus::notReady);
	VHAL_CHECK_EQ(tooLarge.Size(), 0);
}


// A copy of a run-time ring shares its memory with the source, as a copy of a Memory::External ring does, and keeps its own indexes: the
// elements a copy pushes land in the memory the source reads, and the source's size does not change.
void TestCopySharesTheMemory() {
	std::array<uint8, 4> memory = {};
	RuntimeRing source{std::span<uint8>(memory)};
	VHAL_CHECK_EQ(source.Push(uint8{1}), ResultStatus::ok);

	RuntimeRing copy = source;
	VHAL_CHECK_EQ(copy.Size(), 1);
	VHAL_CHECK_EQ(copy.Push(uint8{2}), ResultStatus::ok);
	VHAL_CHECK_EQ(memory[1], 2);
	VHAL_CHECK_EQ(copy.Size(), 2);
	VHAL_CHECK_EQ(source.Size(), 1);
	VHAL_CHECK_EQ(source.MaxSize(), 4);
}


// Runs one seeded sequence of operations on a fixed ring and a run-time ring of the same capacity, and compares them after every step.
template <uint32 Capacity>
void CompareWithFixed(uint32 seed) {
	using FixedRing = RingBuffer<uint8, Capacity, Memory::Inside, RingAccess::locked, RingMarks::transactional>;

	FixedRing fixed;
	std::array<uint8, Capacity> memory = {};
	RuntimeMarkRing runtime{std::span<uint8>(memory)};

	VHAL_CHECK_EQ(runtime.MaxSize(), fixed.MaxSize());

	std::mt19937 random(seed);
	std::vector<uint8> fixedOut(Capacity + 2U, 0);
	std::vector<uint8> runtimeOut(Capacity + 2U, 0);

	for (uint32 step = 0; step < 20000U; step++) {
		const uint32 operation = random() % 9U;
		const uint8 value = static_cast<uint8>(random());
		const uint16 count = static_cast<uint16>(random() % (Capacity + 2U));
		const uint16 offset = static_cast<uint16>(random() % (Capacity + 2U));

		if (operation == 0) {
			VHAL_CHECK_EQ(runtime.Push(value), fixed.Push(value));
		} else if (operation == 1) {
			uint8 fixedValue = 0;
			uint8 runtimeValue = 0;
			const bool fixedPopped = fixed.TryPop(fixedValue);
			const bool runtimePopped = runtime.TryPop(runtimeValue);
			VHAL_CHECK_EQ(runtimePopped, fixedPopped);
			VHAL_CHECK_EQ(runtimeValue, fixedValue);
		} else if (operation == 2) {
			VHAL_CHECK_EQ(runtime.Drop(count), fixed.Drop(count));
		} else if (operation == 3) {
			fixedOut.assign(Capacity + 2U, 0);
			runtimeOut.assign(Capacity + 2U, 0);
			VHAL_CHECK_EQ(runtime.PeekMultiple(runtimeOut.data(), count, offset), fixed.PeekMultiple(fixedOut.data(), count, offset));
			for (std::size_t index = 0; index < fixedOut.size(); index++) {
				VHAL_CHECK_EQ(runtimeOut[index], fixedOut[index]);
			}
		} else if (operation == 4) {
			if (random() % 4U == 0U) {
				fixed.Clear();
				runtime.Clear();
			}
		} else if (operation == 5) {
			VHAL_CHECK_EQ(runtime.MarkRead(count), fixed.MarkRead(count));
		} else if (operation == 6) {
			fixed.CommitReads();
			runtime.CommitReads();
		} else if (operation == 7) {
			fixed.RollbackReads();
			runtime.RollbackReads();
		} else {
			std::vector<uint8> fixedTaken(count, 0);
			std::vector<uint8> runtimeTaken(count, 0);
			VHAL_CHECK_EQ(runtime.Pop(std::span<uint8>(runtimeTaken)), fixed.Pop(std::span<uint8>(fixedTaken)));
			VHAL_CHECK_EQ(runtimeTaken.size(), fixedTaken.size());
			for (std::size_t index = 0; index < fixedTaken.size(); index++) {
				VHAL_CHECK_EQ(runtimeTaken[index], fixedTaken[index]);
			}
		}

		VHAL_CHECK_EQ(runtime.Size(), fixed.Size());
		VHAL_CHECK_EQ(runtime.GetUncommittedCount(), fixed.GetUncommittedCount());
		VHAL_CHECK_EQ(runtime.IsFull(), fixed.IsFull());
		VHAL_CHECK_EQ(runtime.IsEmpty(), fixed.IsEmpty());
		VHAL_CHECK_EQ(runtime.GetFreeSpace(), fixed.GetFreeSpace());
	}
}


void TestSameBehaviourAsFixed() {
	for (uint32 seed = 1; seed <= 3U; seed++) {
		CompareWithFixed<1>(seed);
		CompareWithFixed<7>(seed);
		CompareWithFixed<8>(seed);
		CompareWithFixed<100>(seed);
	}
}


}


int main() {
	TestSpanSetsTheCapacity();
	TestCapacityOneAndMaximum();
	TestRebind();
	TestNotReady();
	TestCopySharesTheMemory();
	TestSameBehaviourAsFixed();

	return VhalCheck::Finish("TestRingRuntimeCapacity");
}
