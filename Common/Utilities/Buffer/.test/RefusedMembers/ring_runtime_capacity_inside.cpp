// expect: RingBuffer with size 0 is forbidden: 0 is CapacityFromSpan
#include <Utilities/Buffer/RingBuffer.h>

// A run-time capacity is the length of a span the caller gives, so the storage must be the caller's memory: Memory::Inside has no span.
RingBuffer<uint8, CapacityFromSpan> ring;
