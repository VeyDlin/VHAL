// expect: constraints not satisfied
#include <Utilities/Buffer/RingBuffer.h>
#include <span>

// Rebind gives a run-time ring a new span. A ring whose capacity is fixed has no span to give.
void RebindFixed(std::span<uint8> memory) {
	RingBuffer<uint8, 8, Memory::External> ring{memory};
	static_cast<void>(ring.Rebind(memory));
}
