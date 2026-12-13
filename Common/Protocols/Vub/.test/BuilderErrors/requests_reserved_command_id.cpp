// expect: the ids 0xF0 to 0xFF are reserved for the layer
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	ping = 0xF0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::ping>()
			.NoReply();
}>;


static_assert(Set::commandCount == 1);
