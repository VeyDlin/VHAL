#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <cstddef>

// One size program of a ring of 64 bytes in the singleWriterOverwrite mode. The program pushes the buffer into the ring, which
// overwrites the oldest element once the ring is full, then reads every place of the window from the newest. The image holds the
// code of Push and Newest and the storage of the ring, in exactly 64 elements.


void System::CriticalSection(bool) {
}


static RingBuffer<uint8, 64, Memory::Inside, RingAccess::SIZE_ACCESS> ring;


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = 0;
	for (std::size_t index = 0; index < length; index++) {
		ring.Push(data[index]);
	}

	for (uint16 index = 0; index < ring.MaxSize(); index++) {
		sum += ring.Newest(index);
	}

	return sum;
}
