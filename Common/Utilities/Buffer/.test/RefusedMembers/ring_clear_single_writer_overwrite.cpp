// expect: RingBuffer::Clear is not offered in singleWriterOverwrite mode
#include <Utilities/Buffer/RingBuffer.h>

// The mode has no Clear: the writer keeps the newest elements, and a ring that is not ready holds no element.
void ClearOverwriteRing() {
	RingBuffer<uint8, 4, Memory::Inside, RingAccess::singleWriterOverwrite> ring;
	ring.Clear();
}
