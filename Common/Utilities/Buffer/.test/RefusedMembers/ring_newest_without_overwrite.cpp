// expect: RingBuffer::Newest is not offered in a ring that does not overwrite the oldest element
#include <Utilities/Buffer/RingBuffer.h>

// A locked ring reads its oldest element with Front, Peek or Pop; Newest is the singleWriterOverwrite window's read.
void NewestLockedRing() {
	RingBuffer<uint8, 4> ring;
	static_cast<void>(ring.Newest(0));
}
