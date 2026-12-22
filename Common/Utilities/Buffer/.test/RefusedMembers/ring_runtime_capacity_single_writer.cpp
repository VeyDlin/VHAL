// expect: the run-time capacity form is offered in the locked and callerLocked modes only
#include <Utilities/Buffer/RingBuffer.h>

// The singleWriter mode keeps one slot more than its capacity, which a run-time span does not give, so the form is refused in it.
RingBuffer<uint8, CapacityFromSpan, Memory::External, RingAccess::singleWriter> ring;
