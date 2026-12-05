// expect: constraints not satisfied
#include <Utilities/Buffer/RingBuffer.h>

// The mode is a window read from the newest: it has no Pop.
void PopOverwriteRing() {
	RingBuffer<uint8, 4, Memory::Inside, RingAccess::singleWriterOverwrite> ring;
	static_cast<void>(ring.Pop());
}
