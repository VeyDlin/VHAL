#include <VHAL.h>
#include <VhalCheck.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

// Host tests of writing ahead: WriteAhead copies elements beyond the held ones and counts nothing, and PublishAhead counts them. The
// checks run on a fixed locked ring, a fixed callerLocked ring and a run-time ring of the same capacity, which must agree.


namespace {


constexpr uint32 ringCapacity = 8;

using LockedRing = RingBuffer<uint8, ringCapacity>;
using CallerLockedRing = RingBuffer<uint8, ringCapacity, Memory::Inside, RingAccess::callerLocked>;
using RuntimeRing = RingBuffer<uint8, CapacityFromSpan, Memory::External>;


// Pops count held elements into out.
template <typename RingType>
void PopAll(RingType& ring, std::array<uint8, ringCapacity>& out, uint16 count) {
	for (uint16 index = 0; index < count; index++) {
		uint8 value = 0;
		VHAL_CHECK(ring.TryPop(value));
		out[index] = value;
	}
}


// The read slot moves to slot 6, so a write at offset 0 goes to slots 6, 7 and 0.
template <typename RingType>
void CheckWriteAheadAcrossTheWrap(RingType& ring) {
	for (uint8 index = 0; index < 6; index++) {
		VHAL_CHECK_EQ(ring.Push(index), ResultStatus::ok);
		uint8 value = 0;
		VHAL_CHECK(ring.TryPop(value));
	}

	const std::array<uint8, 3> written = {0x11, 0x22, 0x33};
	VHAL_CHECK_EQ(ring.WriteAhead(0, std::span<const uint8>(written)), 3);
	VHAL_CHECK_EQ(ring.Size(), 0);
	VHAL_CHECK_EQ(ring.PublishAhead(3), 3);
	VHAL_CHECK_EQ(ring.Size(), 3);

	std::array<uint8, ringCapacity> out = {};
	PopAll(ring, out, 3);
	VHAL_CHECK_EQ(out[0], 0x11);
	VHAL_CHECK_EQ(out[1], 0x22);
	VHAL_CHECK_EQ(out[2], 0x33);
}


// Five elements are held, so three places are free. An offset at or past the free space writes nothing, and a copy that runs past the
// free space is cut at it.
template <typename RingType>
void CheckWriteAheadPastTheFreeSpace(RingType& ring) {
	for (uint8 index = 0; index < 5; index++) {
		VHAL_CHECK_EQ(ring.Push(index), ResultStatus::ok);
	}

	const std::array<uint8, 5> written = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4};
	VHAL_CHECK_EQ(ring.WriteAhead(3, std::span<const uint8>(written)), 0);
	VHAL_CHECK_EQ(ring.WriteAhead(4, std::span<const uint8>(written)), 0);
	VHAL_CHECK_EQ(ring.WriteAhead(2, std::span<const uint8>(written)), 1);
	VHAL_CHECK_EQ(ring.PublishAhead(10), 3);
	VHAL_CHECK_EQ(ring.Size(), ringCapacity);
	VHAL_CHECK_EQ(ring.PublishAhead(1), 0);

	// The copy at offset 2 put 0xA0 at place 5 + 2 = 7, the last slot.
	std::array<uint8, ringCapacity> out = {};
	PopAll(ring, out, ringCapacity);
	VHAL_CHECK_EQ(out[0], 0);
	VHAL_CHECK_EQ(out[4], 4);
	VHAL_CHECK_EQ(out[7], 0xA0);
}


// Writes go in at offset 3 and then at offset 0; the publish of five places them in order behind the held ones: the first five slots.
template <typename RingType>
void CheckPublishInTwoParts(RingType& ring) {
	const std::array<uint8, 2> later = {0xD0, 0xD1};
	const std::array<uint8, 3> earlier = {0xA0, 0xA1, 0xA2};
	VHAL_CHECK_EQ(ring.WriteAhead(3, std::span<const uint8>(later)), 2);
	VHAL_CHECK_EQ(ring.WriteAhead(0, std::span<const uint8>(earlier)), 3);
	VHAL_CHECK_EQ(ring.PublishAhead(5), 5);

	std::array<uint8, ringCapacity> out = {};
	PopAll(ring, out, 5);
	VHAL_CHECK_EQ(out[0], 0xA0);
	VHAL_CHECK_EQ(out[1], 0xA1);
	VHAL_CHECK_EQ(out[2], 0xA2);
	VHAL_CHECK_EQ(out[3], 0xD0);
	VHAL_CHECK_EQ(out[4], 0xD1);
}


// The write is at the held end. Popping an older element moves the oldest slot, not the held end, so the places written ahead stay where
// they are and PublishAhead counts them after the pop.
template <typename RingType>
void CheckPopBetweenWriteAndPublish(RingType& ring) {
	for (uint8 index = 1; index <= 3; index++) {
		VHAL_CHECK_EQ(ring.Push(index), ResultStatus::ok);
	}

	const std::array<uint8, 2> written = {0xB0, 0xB1};
	VHAL_CHECK_EQ(ring.WriteAhead(0, std::span<const uint8>(written)), 2);

	uint8 value = 0;
	VHAL_CHECK(ring.TryPop(value));
	VHAL_CHECK_EQ(value, 1);
	VHAL_CHECK_EQ(ring.PublishAhead(2), 2);

	std::array<uint8, ringCapacity> out = {};
	PopAll(ring, out, 4);
	VHAL_CHECK_EQ(out[0], 2);
	VHAL_CHECK_EQ(out[1], 3);
	VHAL_CHECK_EQ(out[2], 0xB0);
	VHAL_CHECK_EQ(out[3], 0xB1);
}


void TestWriteAheadAcrossTheWrap() {
	LockedRing locked;
	CheckWriteAheadAcrossTheWrap(locked);

	CallerLockedRing callerLocked;
	CheckWriteAheadAcrossTheWrap(callerLocked);

	std::array<uint8, ringCapacity> memory = {};
	RuntimeRing runtime{std::span<uint8>(memory)};
	CheckWriteAheadAcrossTheWrap(runtime);
}


void TestWriteAheadPastTheFreeSpace() {
	LockedRing locked;
	CheckWriteAheadPastTheFreeSpace(locked);

	CallerLockedRing callerLocked;
	CheckWriteAheadPastTheFreeSpace(callerLocked);

	std::array<uint8, ringCapacity> memory = {};
	RuntimeRing runtime{std::span<uint8>(memory)};
	CheckWriteAheadPastTheFreeSpace(runtime);
}


void TestPublishInTwoParts() {
	LockedRing locked;
	CheckPublishInTwoParts(locked);

	CallerLockedRing callerLocked;
	CheckPublishInTwoParts(callerLocked);

	std::array<uint8, ringCapacity> memory = {};
	RuntimeRing runtime{std::span<uint8>(memory)};
	CheckPublishInTwoParts(runtime);
}


void TestPopBetweenWriteAndPublish() {
	LockedRing locked;
	CheckPopBetweenWriteAndPublish(locked);

	CallerLockedRing callerLocked;
	CheckPopBetweenWriteAndPublish(callerLocked);

	std::array<uint8, ringCapacity> memory = {};
	RuntimeRing runtime{std::span<uint8>(memory)};
	CheckPopBetweenWriteAndPublish(runtime);
}


// The memory of the largest run-time ring: 65535 elements.
std::array<uint8, 65535> maximumMemory = {};


// A run-time ring of 65535 elements. The held end is at slot 60000 and the read slot at 59990, so the written places run up to the end of
// the storage and wrap to slot 0; the 16-bit places of WriteAhead and PublishAhead must not overflow at that size.
void TestWriteAheadAtMaximumCapacity() {
	constexpr uint32 maximum = 65535U;
	constexpr uint32 held = 60000U;
	constexpr uint32 dropped = 59990U;
	constexpr uint32 written = 10000U;

	RuntimeRing ring{std::span<uint8>(maximumMemory)};
	VHAL_CHECK(ring.Ready());
	VHAL_CHECK_EQ(ring.MaxSize(), maximum);

	std::vector<uint8> input(held);
	for (std::size_t index = 0; index < input.size(); index++) {
		input[index] = static_cast<uint8>(index % 251U);
	}
	VHAL_CHECK_EQ(ring.Push(std::span<const uint8>(input)), held);
	VHAL_CHECK_EQ(ring.Drop(dropped), dropped);
	VHAL_CHECK_EQ(ring.Size(), 10);

	std::vector<uint8> later(written);
	for (std::size_t index = 0; index < later.size(); index++) {
		later[index] = static_cast<uint8>(index % 239U);
	}
	VHAL_CHECK_EQ(ring.WriteAhead(0, std::span<const uint8>(later)), written);
	VHAL_CHECK_EQ(ring.Size(), 10);
	VHAL_CHECK_EQ(ring.PublishAhead(written), written);
	VHAL_CHECK_EQ(ring.Size(), 10U + written);

	uint8 value = 0;
	for (std::size_t index = dropped; index < held; index++) {
		VHAL_CHECK(ring.TryPop(value));
		VHAL_CHECK_EQ(value, input[index]);
	}
	for (std::size_t index = 0; index < later.size(); index++) {
		VHAL_CHECK(ring.TryPop(value));
		VHAL_CHECK_EQ(value, later[index]);
	}
	VHAL_CHECK(!ring.TryPop(value));
	VHAL_CHECK(ring.IsEmpty());

	// Empty again: a write of the whole capacity fills the ring, and a write into the full ring places nothing.
	std::vector<uint8> full(maximum, 0x5AU);
	VHAL_CHECK_EQ(ring.WriteAhead(0, std::span<const uint8>(full)), maximum);
	VHAL_CHECK_EQ(ring.PublishAhead(maximum), maximum);
	VHAL_CHECK(ring.IsFull());
	VHAL_CHECK_EQ(ring.WriteAhead(0, std::span<const uint8>(full)), 0);
	VHAL_CHECK_EQ(ring.PublishAhead(1), 0);
}


}


int main() {
	TestWriteAheadAcrossTheWrap();
	TestWriteAheadPastTheFreeSpace();
	TestPublishInTwoParts();
	TestPopBetweenWriteAndPublish();
	TestWriteAheadAtMaximumCapacity();

	return VhalCheck::Finish("TestRingWriteAhead");
}
