// expect: FlashEeprom: the chunk count is more than the keys the log takes
#include <Drivers/Memory/EEPROM/FlashEeprom.h>


// 1 MiB in 16-byte chunks is 65536 chunks, one more than the 65520 keys below the log's reserved range, so it is refused.
EEPROM::FlashEeprom<1048576, 16> eeprom;
