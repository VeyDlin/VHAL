#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <cstddef>

// One size program of a ring of 64 bytes, in the access mode named by SIZE_ACCESS. The program pushes the buffer into the ring, then takes
// each element out with Pop(), which returns a Result. The critical section of a port is stubbed here, as in SizeRing.cpp.


void System::CriticalSection(bool) {
}


static RingBuffer<uint8, 64, Memory::Inside, RingAccess::SIZE_ACCESS> ring;


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = 0;
	for (std::size_t index = 0; index < length; index++) {
		ring.Push(data[index]);
	}

	for (std::size_t index = 0; index < length; index++) {
		Result<uint8> item = ring.Pop();
		if (item.IsOk()) {
			sum += *item;
		}
	}

	return sum;
}
