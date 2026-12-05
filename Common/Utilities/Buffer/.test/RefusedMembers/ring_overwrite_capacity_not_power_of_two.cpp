// expect: A singleWriterOverwrite RingBuffer needs a power-of-two capacity
#include <Utilities/Buffer/RingBuffer.h>

// The mode's write count is masked into the slots, so the capacity is a power of two.
RingBuffer<uint8, 3, Memory::Inside, RingAccess::singleWriterOverwrite> ring;
