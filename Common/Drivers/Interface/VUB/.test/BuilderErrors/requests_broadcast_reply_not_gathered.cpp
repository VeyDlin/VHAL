// expect: VUB: a broadcast command with a reply is Gathered(): one delivered final per node cannot be matched
#include <Drivers/Interface/VUB/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	ask = 0x12
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::ask>()
			.Reply<SnippetStatus>()
			.Broadcastable()
			.ReplyTimeoutMs(5000);
}>;


static_assert(Set::commandCount == 1);
