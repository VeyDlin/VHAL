// expect: constraints not satisfied
#include <Utilities/Buffer/RingBuffer.h>
#include <span>

// An element with a copy constructor of its own is not trivially copyable, so the ring cannot copy it as bytes.
struct CopiedByConstructor {
	int value = 0;

	CopiedByConstructor() = default;
	CopiedByConstructor(const CopiedByConstructor& other)
		: value(other.value) {
	}
	CopiedByConstructor& operator=(const CopiedByConstructor&) = default;
};


void WriteAheadNotTrivial(std::span<const CopiedByConstructor> elements) {
	RingBuffer<CopiedByConstructor, 4> ring;
	static_cast<void>(ring.WriteAhead(0, elements));
}
