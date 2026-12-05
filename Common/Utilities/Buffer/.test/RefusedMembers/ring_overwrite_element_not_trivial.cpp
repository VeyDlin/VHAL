// expect: A singleWriterOverwrite RingBuffer needs a trivially copyable element
#include <Utilities/Buffer/RingBuffer.h>

// The writer and the reader access one slot as a whole value, so the element must be trivially copyable.
struct NonTrivial {
	uint32 value = 0;

	NonTrivial() = default;
	NonTrivial(const NonTrivial& other)
		: value(other.value) {
	}
};

RingBuffer<NonTrivial, 4, Memory::Inside, RingAccess::singleWriterOverwrite> ring;
