// expect: VUB: a broadcast command with a reply is Gathered(): one delivered final per node cannot be matched
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	ask = 0x12
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::ask>()
			.Reply<SnippetStatus>()
			.Broadcastable()
			.ReplyTimeoutMs(5000);
}>;


static_assert(Set::commandCount == 1);
