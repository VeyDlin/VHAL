// expect: Transfers on an address block are not built yet
#include <Protocols/Vub/Address/Address.h>
#include <Protocols/Vub/Requests.h>


enum class SnippetCommand : uint8 {
	read = 0x21
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::read>()
			.Reply<SnippetStatus>()
			.Download()
			.TicketTimeoutMs(10000);
}>;


// A transfer on a layer whose meta is an AddressMeta: the peer of its parts is not carried yet, so the layer is refused.
using SnippetLayer = Vub::RequestsOf<Set, Vub::Handlers<>, Vub::RequestsOptions{.tickets = 1, .transfers = 1}, Vub::AddressMeta>;


static_assert(SnippetLayer::fingerprint == 0x52455131);
