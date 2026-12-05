// expect: Gathered() is for a command with a Reply<Status>()
#include <Drivers/Interface/VUB/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	note = 0x12
};


// A command with no reply has no final to gather: Gathered() is for a Reply<Status>() command.
using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::note>()
			.NoReply()
			.Gathered();
}>;


static_assert(Set::commandCount == 1);
