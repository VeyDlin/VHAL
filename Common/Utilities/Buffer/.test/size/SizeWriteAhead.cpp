#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>

// One size program of a run-time capacity ring of 64 bytes in the access mode named by SIZE_ACCESS, which writes ahead. Each step writes
// eight elements behind the held ones, publishes them, and drops them. The image holds the code of WriteAhead, PublishAhead and Drop. The
// critical section of a port is stubbed here, as in SizeRing.cpp.


void System::CriticalSection(bool) {
}


static std::array<uint8, 64> ringMemory = {};
static RingBuffer<uint8, CapacityFromSpan, Memory::External, RingAccess::SIZE_ACCESS> ring{std::span<uint8>(ringMemory)};


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = 0;
	for (std::size_t index = 0; index + 8U <= length; index += 8U) {
		const uint16 written = ring.WriteAhead(0, std::span<const uint8>(data + index, 8U));
		sum += ring.Drop(ring.PublishAhead(written));
	}

	return sum;
}
