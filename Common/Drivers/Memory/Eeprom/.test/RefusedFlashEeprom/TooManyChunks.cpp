// expect: FlashEeprom: the chunk count is more than the keys the store takes
#include <Drivers/Memory/Eeprom/FlashEeprom.h>


// 1 MiB in 16-byte chunks is 65536 chunks, one more than the 65520 keys below the store's reserved range, so it is refused.
Eeprom::FlashEeprom<1048576, 16> eeprom;
