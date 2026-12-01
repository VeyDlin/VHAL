#include <Utilities/Buffer/RingBuffer.h>
#include <Utilities/DataTypes.h>
#include <cstddef>

// One size program of a transactional ring of 64 bytes, in the access mode named by SIZE_ACCESS. The program pushes the buffer into the
// ring, marks each element as read and commits the marks, so the image holds the code of MarkRead, CommitReads and the mark count of the
// cursor. The critical section of a port is stubbed here, as in SizeRing.cpp.


void System::CriticalSection(bool) {
}


static RingBuffer<uint8, 64, Memory::Inside, RingAccess::SIZE_ACCESS, RingMarks::transactional> ring;


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = 0;
	for (std::size_t index = 0; index < length; index++) {
		ring.Push(data[index]);
	}

	for (std::size_t index = 0; index < length; index++) {
		if (ring.MarkRead(1) == ResultStatus::ok) {
			sum += ring.GetUncommittedCount();
		}

		ring.CommitReads();
	}

	return sum;
}
