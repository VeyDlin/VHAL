#include <Utilities/Memory/.test/SimCheck.h>
#include <Drivers/Interface/VUB/Storage.h>
#include <Utilities/Buffer/PacketQueue.h>
#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Storage.h>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>


// The storages of the VUB stack: an enabled storage whose policy has no memory is not ready, and refuses its writes, so a caller that does
// not check Ready() gets no elements. The rings and queues are the shared classes, which carry the same checks; the timed ring is VUB's own.
// The heap's host definitions come from the Memory simulation's check header.


#define SIM_EXPECT(condition) SIM_CHECK(condition)


alignas(8) std::uint8_t vubStorageTinyArena[64];
Memory::Heap<> vubStorageTinyHeap(vubStorageTinyArena, sizeof(vubStorageTinyArena));

alignas(8) std::uint8_t vubStorageArena[1024];
Memory::Heap<> vubStorageHeap(vubStorageArena, sizeof(vubStorageArena));


void TestBufferFromHeapTooSmall() {
	VUB::Buffer<true, 256, 1, Memory::PinnedFromHeap<vubStorageTinyHeap>> buffer;
	SIM_EXPECT(!buffer.Ready());
	SIM_EXPECT(buffer.Span().size() == 0);
	SIM_EXPECT(std::as_const(buffer).Span().size() == 0);
}


void TestBufferFromHeapReady() {
	VUB::Buffer<true, 32, 2, Memory::PinnedFromHeap<vubStorageHeap>> buffer;
	SIM_EXPECT(buffer.Ready());
	SIM_EXPECT(buffer.Span().size() == 32);
	buffer.Span()[31] = 9;
	SIM_EXPECT(std::as_const(buffer).Span()[31] == 9);
}


void TestRingFromHeapTooSmall() {
	RingBuffer<uint8, 512, Memory::PinnedFromHeap<vubStorageTinyHeap>, RingAccess::singleWriter> ring;
	SIM_EXPECT(!ring.Ready());
	SIM_EXPECT(ring.Push(static_cast<uint8>(1)) == ResultStatus::notReady);
	SIM_EXPECT(ring.Size() == 0);
}


void TestTimedRingFromHeapTooSmall() {
	VUB::TimedRing<512, Memory::PinnedFromHeap<vubStorageTinyHeap>> timed;
	SIM_EXPECT(!timed.Ready());
	SIM_EXPECT(timed.Push(1, 2) == ResultStatus::notReady);
	SIM_EXPECT(timed.Size() == 0);
}


void TestTimedRingFromHeapReady() {
	VUB::TimedRing<16, Memory::PinnedFromHeap<vubStorageHeap>> timed;
	SIM_EXPECT(timed.Ready());
	SIM_EXPECT(timed.Push(7, 1234) == ResultStatus::ok);
	uint8 value = 0;
	uint32 stamp = 0;
	SIM_EXPECT(timed.Pop(value, stamp) == ResultStatus::ok);
	SIM_EXPECT(value == 7);
	SIM_EXPECT(stamp == 1234);
	SIM_EXPECT(timed.Pop(value, stamp) == ResultStatus::empty);
}


void TestPacketQueueFromHeapTooSmall() {
	PacketQueue<8, 64, Memory::PinnedFromHeap<vubStorageTinyHeap>, RingAccess::callerLocked> queue;
	SIM_EXPECT(!queue.Ready());
	const uint8 one[] = {1};
	SIM_EXPECT(queue.Push(std::span<const uint8>(one, 1), 0) == ResultStatus::notReady);
	SIM_EXPECT(queue.Count() == 0);
}


void TestPacketQueueFromHeapReady() {
	PacketQueue<4, 16, Memory::PinnedFromHeap<vubStorageHeap>, RingAccess::callerLocked> queue;
	SIM_EXPECT(queue.Ready());
	SIM_EXPECT(queue.Count() == 0);
}


void TestDisabledStoragesAreReady() {
	VUB::Buffer<false, 256, 8, Memory::PinnedFromHeap<vubStorageTinyHeap>> buffer;
	SIM_EXPECT(buffer.Ready());
	SIM_EXPECT(buffer.Span().size() == 0);

	VUB::Disabled<9> disabled;
	SIM_EXPECT(disabled.Ready());
}


int main() {
	TestBufferFromHeapTooSmall();
	TestBufferFromHeapReady();
	TestRingFromHeapTooSmall();
	TestTimedRingFromHeapTooSmall();
	TestTimedRingFromHeapReady();
	TestPacketQueueFromHeapTooSmall();
	TestPacketQueueFromHeapReady();
	TestDisabledStoragesAreReady();
	return MemorySim::Finish("TestVubStorage");
}
