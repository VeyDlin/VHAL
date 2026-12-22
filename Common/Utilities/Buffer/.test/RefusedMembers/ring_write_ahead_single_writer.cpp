// expect: constraints not satisfied
#include <Utilities/Buffer/RingBuffer.h>
#include <span>

// A singleWriter ring has no writing ahead: its producer writes only the free slots after the held ones.
void WriteAheadSingleWriter(std::span<const uint8> elements) {
	RingBuffer<uint8, 8, Memory::Inside, RingAccess::singleWriter> ring;
	static_cast<void>(ring.WriteAhead(0, elements));
}
