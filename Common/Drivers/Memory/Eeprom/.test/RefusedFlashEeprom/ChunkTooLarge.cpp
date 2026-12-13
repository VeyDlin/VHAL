// expect: FlashEeprom: ChunkSize is outside 4 to 64 bytes
#include <Drivers/Memory/Eeprom/FlashEeprom.h>


// A chunk of 128 bytes is refused when the class is instantiated.
Eeprom::FlashEeprom<256, 128> eeprom;
