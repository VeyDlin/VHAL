// expect: RegisterScript: the script is larger than its builder capacity
#include <Utilities/Data/RegisterMap/RegisterScript.h>


// A capacity of 8 bytes holds the head and four more bytes; the one-pair write list needs five.
constexpr auto Overflow = RawScript<0x3C, 16, 8, 8>()
	.Pairs({ { 0x0103, 0x01 } })
	.Build();
