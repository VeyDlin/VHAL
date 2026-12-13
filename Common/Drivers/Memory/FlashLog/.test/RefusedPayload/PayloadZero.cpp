// expect: FlashGroupLog: MaxPayload is outside 1 to 65535 bytes
#include <Drivers/Memory/FlashLog/FlashGroupLog.h>


// A log with no payload byte is refused when the class is instantiated.
FlashGroupLog<0> log;
