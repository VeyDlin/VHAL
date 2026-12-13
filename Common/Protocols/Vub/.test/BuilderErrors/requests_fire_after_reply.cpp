// expect: a command has one reply declaration: Reply, NoReply or Fire
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	stop = 0x13
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::stop>()
			.Reply<SnippetStatus>()
			.Fire();
}>;


static_assert(Set::commandCount == 1);
