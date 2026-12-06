// expect: FlashEeprom: ChunkSize is outside 4 to 64 bytes
#include <Drivers/Memory/EEPROM/FlashEeprom.h>


// A chunk of 2 bytes is refused when the class is instantiated.
EEPROM::FlashEeprom<64, 2> eeprom;
