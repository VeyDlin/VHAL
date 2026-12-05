#include <VHAL.h>
#include <VhalCheck.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/Memory/Storage.h>
#include <array>
#include <cstdint>
#include <span>
#include <utility>


// Host tests of the singleWriterOverwrite mode: a window of the newest BufferSize elements, read by index from the newest, with no
// critical section. A fresh ring reads zeros where nothing has been written; a push never refuses for a full ring, it overwrites
// the oldest element. The storage holds exactly BufferSize elements.


// The friend of RingBuffer: a test sets the 32-bit count, so the wrap needs no 2^32 pushes.
struct RingBufferTestAccess {
	template <typename Ring>
	static void SetCount(Ring& ring, uint32 count) {
		ring.cursor.count.store(count, std::memory_order_relaxed);
	}
};


namespace {


using Window = RingBuffer<uint8, 4, Memory::Inside, RingAccess::singleWriterOverwrite>;


template <typename Call>
uint32 SectionsTaken(Call&& call) {
	uint32 before = simCriticalEnters;
	call();
	return simCriticalEnters - before;
}


// A fresh ring has written nothing, so every place of the window reads zero. The window is addressed from the newest.
void FreshRingReadsZero() {
	Window ring;
	VHAL_CHECK(ring.Ready());
	VHAL_CHECK_EQ(ring.MaxSize(), static_cast<uint32>(4));
	for (uint32 index = 0; index < ring.MaxSize(); index++) {
		VHAL_CHECK_EQ(ring.Newest(index), static_cast<uint8>(0));
	}
}


// The pushes before the window is full fill their places, and the empty places ahead of them stay zero.
void NewestCountsFromTheNewest() {
	Window ring;
	VHAL_CHECK_EQ(ring.Push(static_cast<uint8>(10)), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.Push(static_cast<uint8>(20)), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.Newest(0), static_cast<uint8>(20));
	VHAL_CHECK_EQ(ring.Newest(1), static_cast<uint8>(10));
	VHAL_CHECK_EQ(ring.Newest(2), static_cast<uint8>(0));
	VHAL_CHECK_EQ(ring.Newest(3), static_cast<uint8>(0));

	VHAL_CHECK_EQ(ring.Push(static_cast<uint8>(30)), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.Push(static_cast<uint8>(40)), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.Newest(0), static_cast<uint8>(40));
	VHAL_CHECK_EQ(ring.Newest(1), static_cast<uint8>(30));
	VHAL_CHECK_EQ(ring.Newest(2), static_cast<uint8>(20));
	VHAL_CHECK_EQ(ring.Newest(3), static_cast<uint8>(10));
}


// A full ring keeps the newest elements: the push overwrites the oldest one instead of refusing.
void AFullRingOverwritesTheOldest() {
	Window ring;
	for (uint8 value = 1; value <= 9; value++) {
		VHAL_CHECK_EQ(ring.Push(value), ResultStatus::ok);
	}

	VHAL_CHECK_EQ(ring.Newest(0), static_cast<uint8>(9));
	VHAL_CHECK_EQ(ring.Newest(1), static_cast<uint8>(8));
	VHAL_CHECK_EQ(ring.Newest(2), static_cast<uint8>(7));
	VHAL_CHECK_EQ(ring.Newest(3), static_cast<uint8>(6));
}


// TryPush is the per-element push of the mode: it writes and returns true while the storage is ready.
void TryPushAlwaysWrites() {
	Window ring;
	for (uint8 value = 1; value <= 20; value++) {
		VHAL_CHECK(ring.TryPush(value));
	}
	VHAL_CHECK_EQ(ring.Newest(0), static_cast<uint8>(20));
	VHAL_CHECK_EQ(ring.Newest(3), static_cast<uint8>(17));

	uint8 pointerValue = 21;
	VHAL_CHECK_EQ(ring.Push(&pointerValue), ResultStatus::ok);
	VHAL_CHECK_EQ(ring.Newest(0), static_cast<uint8>(21));
}


// Capacity one is a window of the last element, and capacity four wraps at every fifth push.
void SmallCapacitiesWrap() {
	RingBuffer<uint8, 1, Memory::Inside, RingAccess::singleWriterOverwrite> one;
	VHAL_CHECK_EQ(one.Newest(0), static_cast<uint8>(0));
	VHAL_CHECK_EQ(one.Push(static_cast<uint8>(7)), ResultStatus::ok);
	VHAL_CHECK_EQ(one.Newest(0), static_cast<uint8>(7));
	VHAL_CHECK_EQ(one.Push(static_cast<uint8>(8)), ResultStatus::ok);
	VHAL_CHECK_EQ(one.Newest(0), static_cast<uint8>(8));

	RingBuffer<uint8, 4, Memory::Inside, RingAccess::singleWriterOverwrite> four;
	VHAL_CHECK_EQ(four.Push(static_cast<uint8>(1)), ResultStatus::ok);
	VHAL_CHECK_EQ(four.Push(static_cast<uint8>(2)), ResultStatus::ok);
	VHAL_CHECK_EQ(four.Newest(0), static_cast<uint8>(2));
	VHAL_CHECK_EQ(four.Newest(1), static_cast<uint8>(1));
	VHAL_CHECK_EQ(four.Newest(2), static_cast<uint8>(0));
	VHAL_CHECK_EQ(four.Newest(3), static_cast<uint8>(0));

	for (uint8 value = 3; value <= 7; value++) {
		VHAL_CHECK_EQ(four.Push(value), ResultStatus::ok);
	}
	VHAL_CHECK_EQ(four.Newest(0), static_cast<uint8>(7));
	VHAL_CHECK_EQ(four.Newest(1), static_cast<uint8>(6));
	VHAL_CHECK_EQ(four.Newest(2), static_cast<uint8>(5));
	VHAL_CHECK_EQ(four.Newest(3), static_cast<uint8>(4));
}


// A ring over memory of exactly BufferSize elements is ready and overwrites in place. A shorter span is not ready, refuses every
// push, and reads zero.
void ExternalNeedsExactlyN() {
	constexpr uint32 capacity = 8;
	std::array<uint8, capacity> memory = {};
	RingBuffer<uint8, capacity, Memory::External, RingAccess::singleWriterOverwrite> ring{std::span<uint8>(memory)};
	VHAL_CHECK(ring.Ready());

	for (uint8 value = 1; value <= 10; value++) {
		VHAL_CHECK_EQ(ring.Push(value), ResultStatus::ok);
	}
	VHAL_CHECK_EQ(ring.Newest(0), static_cast<uint8>(10));
	VHAL_CHECK_EQ(ring.Newest(1), static_cast<uint8>(9));
	VHAL_CHECK_EQ(ring.Newest(7), static_cast<uint8>(3));

	std::array<uint8, capacity - 1> shortMemory = {};
	RingBuffer<uint8, capacity, Memory::External, RingAccess::singleWriterOverwrite> shortRing{std::span<uint8>(shortMemory)};
	VHAL_CHECK(!shortRing.Ready());
	VHAL_CHECK_EQ(shortRing.Push(static_cast<uint8>(1)), ResultStatus::notReady);
	VHAL_CHECK(!shortRing.TryPush(static_cast<uint8>(1)));
	VHAL_CHECK_EQ(shortRing.Newest(0), static_cast<uint8>(0));
}


// The mode takes no critical section: the writer is the only context that touches the index, and the reader never takes one.
void NoCriticalSections() {
	Window ring;
	VHAL_CHECK_EQ(SectionsTaken([&] { ring.Push(static_cast<uint8>(1)); }), 0u);
	VHAL_CHECK_EQ(SectionsTaken([&] { ring.TryPush(static_cast<uint8>(2)); }), 0u);
	VHAL_CHECK_EQ(SectionsTaken([&] { (void)ring.Newest(0); }), 0u);
	VHAL_CHECK_EQ(SectionsTaken([&] { (void)ring.MaxSize(); }), 0u);
}


// A move carries the window and resets the source.
void MoveCarriesTheWindow() {
	Window source;
	for (uint8 value = 1; value <= 6; value++) {
		VHAL_CHECK_EQ(source.Push(value), ResultStatus::ok);
	}

	Window target(std::move(source));
	VHAL_CHECK_EQ(target.Newest(0), static_cast<uint8>(6));
	VHAL_CHECK_EQ(target.Newest(3), static_cast<uint8>(3));
	VHAL_CHECK_EQ(source.Push(static_cast<uint8>(9)), ResultStatus::ok);
	VHAL_CHECK_EQ(source.Newest(0), static_cast<uint8>(9));
}


// The largest capacity of the mode: 131072 places, above the 16-bit index of the other modes, and the mask wraps the count.
void LargestCapacityWraps() {
	static RingBuffer<uint8, 131072, Memory::Inside, RingAccess::singleWriterOverwrite> ring;
	constexpr uint32 capacity = 131072;
	constexpr uint32 pushes = capacity + 10;
	for (uint32 value = 0; value < pushes; value++) {
		VHAL_CHECK_EQ(ring.Push(static_cast<uint8>(value)), ResultStatus::ok);
	}

	// The newest place holds the last push, and every place holds the value that many pushes before it.
	for (uint32 index = 0; index < 4; index++) {
		VHAL_CHECK_EQ(ring.Newest(index), static_cast<uint8>((pushes - 1 - index) & 0xFF));
	}
	VHAL_CHECK_EQ(ring.Newest(capacity - 1), static_cast<uint8>((pushes - capacity) & 0xFF));
}


// The 32-bit count reaches its end and wraps to zero; the mask keeps the window continuous across the wrap. The test sets the count
// directly, so it needs no 2^32 pushes.
void CountWrapsAtThirtyTwoBits() {
	Window ring;
	for (uint8 value = 1; value <= 4; value++) {
		VHAL_CHECK_EQ(ring.Push(value), ResultStatus::ok);
	}

	// The next push writes slot 0, so the count is the largest value with the same four slots before it.
	RingBufferTestAccess::SetCount(ring, 0xFFFFFFFF - 3);
	for (uint32 place = 0; place < 4; place++) {
		VHAL_CHECK_EQ(ring.Newest(place), static_cast<uint8>(4 - place));
	}

	const uint8 pushed[] = {5, 6, 7, 8, 9};
	const uint8 windows[5][4] = {
		{5, 4, 3, 2},
		{6, 5, 4, 3},
		{7, 6, 5, 4},
		{8, 7, 6, 5},
		{9, 8, 7, 6}};
	for (uint32 step = 0; step < 5; step++) {
		VHAL_CHECK_EQ(ring.Push(pushed[step]), ResultStatus::ok);
		for (uint32 place = 0; place < 4; place++) {
			VHAL_CHECK_EQ(ring.Newest(place), windows[step][place]);
		}
	}
}


// A static ring of the mode is constant-initialized: the constinit declaration does not compile when the constructor is not constexpr.
void ConstantInitialized() {
	static constinit Window ring;
	VHAL_CHECK_EQ(ring.Newest(0), static_cast<uint8>(0));
}


}


int main() {
	FreshRingReadsZero();
	NewestCountsFromTheNewest();
	AFullRingOverwritesTheOldest();
	TryPushAlwaysWrites();
	SmallCapacitiesWrap();
	ExternalNeedsExactlyN();
	NoCriticalSections();
	MoveCarriesTheWindow();
	LargestCapacityWraps();
	CountWrapsAtThirtyTwoBits();
	ConstantInitialized();

	return VhalCheck::Finish("TestRingOverwrite");
}
