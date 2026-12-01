// expect: invalid conversion from 'const
#include <Utilities/Buffer/RingBuffer.h>

// A singleWriter ring has no mutable Front: the producer does not own the consumer's element.
void MutableFrontSingleWriterRing() {
	RingBuffer<uint8, 4, Memory::Inside, RingAccess::singleWriter> ring;
	uint8* front = ring.Front();
	static_cast<void>(front);
}
