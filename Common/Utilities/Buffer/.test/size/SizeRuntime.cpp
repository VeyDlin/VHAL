#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>

// One size program of a run-time capacity ring of 64 bytes in the access mode named by SIZE_ACCESS. The ring takes its capacity from a
// static array of 64 elements. The program pushes the buffer, then peeks it at an offset and pops it. The critical section of a port is
// stubbed here, as in SizeRing.cpp. The ring is constructed at start-up, which the image carries as the constructor's code.


void System::CriticalSection(bool) {
}


static std::array<uint8, 64> ringMemory = {};
static RingBuffer<uint8, CapacityFromSpan, Memory::External, RingAccess::SIZE_ACCESS> ring{std::span<uint8>(ringMemory)};


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = 0;
	for (std::size_t index = 0; index < length; index++) {
		ring.Push(data[index]);
	}

	std::array<uint8, 16> peeked = {};
	const uint16 peekedCount = ring.PeekMultiple(peeked.data(), static_cast<uint16>(peeked.size()), 8);
	for (uint16 index = 0; index < peekedCount; index++) {
		sum += peeked[index];
	}

	std::array<uint8, 64> taken = {};
	sum += ring.Pop(std::span<uint8>(taken));

	return sum;
}
