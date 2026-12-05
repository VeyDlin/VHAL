// expect: RegisterScript: the declared size does not match the rows
#include <Utilities/Data/RegisterMap/RegisterScript.h>


// The write row is 7 bytes; the declared size is 8.
constexpr RegisterScript<8> Wrong = RawScript<0x3C, 8, 8>()
	.Write(0x10, 0x01)
	.Build();
