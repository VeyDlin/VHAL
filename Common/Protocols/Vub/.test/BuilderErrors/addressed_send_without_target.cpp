// expect: a chain with an address block sends to a target
#include <Protocols/Vub/Address/Address.h>
#include <Protocols/Vub/Requests.h>
#include <Protocols/Vub/Requests/Addressed.h>


enum class SnippetCommand : uint8 {
	stop = 0x13
};

enum class SnippetStatus : uint8 {
	done = 0
};


using SnippetCommands = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::stop>()
			.Reply<SnippetStatus>()
			.ReplyTimeoutMs(2000);
}>;


class SnippetHandle {
public:
	using CommandSet = SnippetCommands;
};


using SnippetRequests = Vub::AddressedRequests<SnippetHandle, Vub::Address<1, 4>>;


// The chain has an address block, so the send names a target. A send with the body alone is refused at compile time.
void SnippetSend(const SnippetRequests& requests) {
	requests.Send<SnippetCommand::stop, nullptr>(Vub::NoBody{});
}
