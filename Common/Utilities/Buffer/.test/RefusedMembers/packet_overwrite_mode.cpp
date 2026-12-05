// expect: A PacketQueue has no singleWriterOverwrite mode
#include <Utilities/Buffer/PacketQueue.h>

// The overwrite-oldest window is a RingBuffer mode; a packet queue reads and removes the oldest packet instead.
PacketQueue<8, 4, Memory::Inside, RingAccess::singleWriterOverwrite> queue;
