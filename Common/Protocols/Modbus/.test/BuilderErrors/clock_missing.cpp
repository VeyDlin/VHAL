// expect: clock is missing: add Clock<&Fn>() to the RtuBuilder
#include <Protocols/Modbus/Rtu/RtuTransport.h>


using Link = RtuTransport<int, int, +[] {
	return RtuBuilder()
		.Turnaround(2);
}>;


static_assert(Link::settings.turnaroundCharacters == 2);
