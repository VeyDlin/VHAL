// expect: Cancellable() is for a command with a Reply<Status>() earlier in the chain
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	reset = 0x14
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::reset>()
			.NoReply()
			.Cancellable();
}>;


static_assert(Set::commandCount == 1);
