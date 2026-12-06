// expect: FlashLog: MaxPayload is outside 1 to 65535 bytes
#include <Drivers/Memory/FlashLog/FlashLog.h>


// A log with no payload byte is refused when the class is instantiated.
FlashLog<0> log;
