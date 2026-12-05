// expect: RegisterScript: the value width is 8 or 16 bits
#include <Utilities/Data/RegisterMap/RegisterScript.h>


constexpr auto Wrong = RawScript<0x3C, 8, 24>()
	.Write(0x10, 0x01)
	.Build();
