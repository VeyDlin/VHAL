// expect: RingCopyBytes is at least 1
#include <Protocols/USB/Class/Common/BufferedBulkChannel.h>

BufferedBulkChannel<256, 256, 2, 1, 0> channel;
