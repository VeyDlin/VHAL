#include <Drivers/Memory/RandomAccess/Record.h>
#include <Drivers/Memory/EEPROM/IC/AT24C256C.h>

// The sizes of the RAM objects of this table, read at compile time. Each declaration of an incomplete Show fails to compile, and the
// diagnostic names the sizeof. Size.cmake compiles this file with -fsyntax-only and reads the numbers back, so the values are the
// compiler's and not a copy kept here.

template<unsigned long long> struct Show;

Show<sizeof(RandomAccess::Record<uint32>)> showRecordU32;
Show<sizeof(EEPROM::AT24C256C)> showI2cEeprom;
