// expect: RegisterScript: device address must be 7 bits
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Wrong = RawScript<0x80, 8, 8>()
	.Write(0x10, 0x01)
	.Build();
