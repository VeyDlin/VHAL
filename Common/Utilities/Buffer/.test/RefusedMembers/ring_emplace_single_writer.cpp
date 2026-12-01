// expect: constraints not satisfied
#include <Utilities/Buffer/RingBuffer.h>

// A singleWriter ring has no Emplace: the producer does not build an element in a slot the consumer may read.
void EmplaceSingleWriterRing() {
	RingBuffer<uint8, 4, Memory::Inside, RingAccess::singleWriter> ring;
	static_cast<void>(ring.Emplace([](uint8& slot) {
		slot = 1;
	}));
}
