// expect: RegisterScript: the address does not fit the address width
#include <Utilities/Data/RegisterMap/RegisterScript.h>


// A 16-bit address in an 8-bit table.
constexpr auto Wrong = RawScript<0x3C, 8, 8>()
	.Pairs({ { 0x0100, 0x01 } })
	.Build();
