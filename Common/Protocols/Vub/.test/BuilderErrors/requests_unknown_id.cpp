// expect: no command of the set has this id
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	reset = 0x14,
	halt = 0x15
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::reset>()
			.NoReply();
}>;


using Missing = Vub::CommandOf<Set, SnippetCommand::halt>;


static_assert(Missing::id == 0x15);
