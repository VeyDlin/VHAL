// expect: give the layer Transfers(n) with n of at least 1
#include "SnippetSupport.h"
#include <Protocols/Vub/Requests.h>


enum class SnippetCommand : uint8 {
	write = 0x22
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::write>()
			.Reply<SnippetStatus>()
			.Upload()
			.TicketTimeoutMs(10000);
}>;


// The command carries data from the requester, and the layer is given Transfers(0): no transfer could run in it, so the layer is refused.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Requests<Set, Vub::Handlers<>>>().Transfers(0)
		.Link<Vub::PacketEnd<64, 512>>()
		.MaxPayload(8)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
