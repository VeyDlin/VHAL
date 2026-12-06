// expect: Transfers on an address block are not built yet
#include <Protocols/VUB/Address/Address.h>
#include <Protocols/VUB/Requests.h>


enum class SnippetCommand : uint8 {
	read = 0x21
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::read>()
			.Reply<SnippetStatus>()
			.Download()
			.TicketTimeoutMs(10000);
}>;


// A transfer on a layer whose meta is an AddressMeta: the peer of its parts is not carried yet, so the layer is refused.
using SnippetLayer = VUB::RequestsOf<Set, VUB::Handlers<>, VUB::RequestsOptions{.tickets = 1, .transfers = 1}, VUB::AddressMeta>;


static_assert(SnippetLayer::fingerprint == 0x52455131);
