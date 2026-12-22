// expect: the run-time capacity form is offered in the locked and callerLocked modes only
#include <Utilities/Buffer/RingBuffer.h>

// The singleWriterOverwrite mode masks its count with a power-of-two capacity, which a run-time span does not give, so the form is refused.
RingBuffer<uint8, CapacityFromSpan, Memory::External, RingAccess::singleWriterOverwrite> ring;
