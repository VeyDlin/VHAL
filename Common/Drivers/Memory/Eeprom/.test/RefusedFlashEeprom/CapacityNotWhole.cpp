// expect: FlashEeprom: Capacity is not a whole number of chunks
#include <Drivers/Memory/Eeprom/FlashEeprom.h>


// A capacity of 60 bytes is not a multiple of the 8-byte chunk, so it is refused when the class is instantiated.
Eeprom::FlashEeprom<60, 8> eeprom;
