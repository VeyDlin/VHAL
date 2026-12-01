// expect: a responder of a layer with an address block is not built yet: it has no peer
#include <Drivers/Interface/VUB/Requests.h>


enum class SnippetCommand : uint8 {
	note = 0x15
};


using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::note>()
			.Fire();
}>;


// The layer answers pings, so it has a responder, and its meta names a peer.
using Layer = VUB::RequestsOf<Set, VUB::Handlers<>, VUB::RequestsOptions{.tickets = 1, .answerPing = true}, VUB::AddressMeta>;


inline void UseLayer() {
	Layer layer;
	(void)layer;
}
