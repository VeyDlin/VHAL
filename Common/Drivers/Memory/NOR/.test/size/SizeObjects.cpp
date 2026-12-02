#include <Drivers/Interface/USB/Class/MSC/MscFunction.h>
#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>

// The sizes of the RAM objects of this table, read at compile time. Each declaration of an incomplete Show fails to compile, and the
// diagnostic names the sizeof. Size.cmake compiles this file with -fsyntax-only and reads the numbers back, so the values are the
// compiler's and not a copy kept here.

template<unsigned long long> struct Show;

Show<sizeof(RawFlashBlockDevice)> showRawFlashBlockDevice;
Show<sizeof(MscFunction<512>)> showMscFunction512;
Show<sizeof(MscFunction<4096>)> showMscFunction4096;
