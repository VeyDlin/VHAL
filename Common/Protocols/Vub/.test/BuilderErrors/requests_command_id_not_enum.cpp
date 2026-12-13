// expect: a command id is a value of an enum class with a uint8 underlying type
#include <Protocols/Vub/Requests/Commands.h>


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<0x12>()
			.NoReply();
}>;


static_assert(Set::commandCount == 1);
