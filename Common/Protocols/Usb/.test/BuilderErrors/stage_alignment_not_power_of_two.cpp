// expect: StageAlignment is a power of two
#include <Protocols/Usb/Class/Common/BufferedBulkChannel.h>

BufferedBulkChannel<256, 256, 2, 1, 64, 48> channel;
