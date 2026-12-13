// expect: an event id is a value of an enum class with a uint8 underlying type
#include <Protocols/Vub/Requests/Commands.h>


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Event<0x40>()
			.Body<Vub::NoBody>();
}>;


static_assert(Set::eventCount == 1);
