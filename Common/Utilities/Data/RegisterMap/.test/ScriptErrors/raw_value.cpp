// expect: RegisterScript: the value does not fit the value width
#include <Utilities/Data/RegisterMap/RegisterScript.h>


// A 16-bit value in an 8-bit table.
constexpr auto Wrong = RawScript<0x3C, 8, 8>()
	.Pairs({ { 0x10, 0x0100 } })
	.Build();
