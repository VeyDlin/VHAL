// expect: A singleWriterOverwrite RingBuffer needs an element of at most 32 bits
#include <Utilities/Buffer/RingBuffer.h>

// One slot access must be one bus access, so a slot holds at most one 32-bit word.
RingBuffer<uint64, 4, Memory::Inside, RingAccess::singleWriterOverwrite> ring;
