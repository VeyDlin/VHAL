// expect: A singleWriterOverwrite RingBuffer has no marked reads
#include <Utilities/Buffer/RingBuffer.h>

// The writer overwrites elements instead of removing them, so a marked read has nothing to keep in place.
RingBuffer<uint8, 4, Memory::Inside, RingAccess::singleWriterOverwrite, RingMarks::transactional> ring;
