// expect: constraints not satisfied
#include <Utilities/Buffer/RingBuffer.h>

// A ring without RingMarks::transactional has no MarkRead: its code and RAM carry no marks.
void MarkReadWithoutOption() {
	RingBuffer<uint8, 4> ring;
	static_cast<void>(ring.MarkRead(1));
}
