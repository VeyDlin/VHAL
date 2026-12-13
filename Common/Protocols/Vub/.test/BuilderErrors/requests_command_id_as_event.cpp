// expect: a command has this id where an event is expected
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	reset = 0x14
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::reset>()
			.NoReply();
}>;


using Wrong = Vub::EventOf<Set, SnippetCommand::reset>;


static_assert(Wrong::id == 0x14);
