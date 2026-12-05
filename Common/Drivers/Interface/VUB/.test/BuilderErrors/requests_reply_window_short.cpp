// expect: VUB: the reply window is shorter than the last slot: ReplyTimeoutMs x 1000 must exceed ReplySlots x ReplySlotUs
#include <Drivers/Interface/VUB/Requests.h>


enum class SnippetCommand : uint8 {
	ask = 0x12
};

enum class SnippetStatus : uint8 {
	done = 0
};


// The requester gives up after 5 ms, but the responder's last of eight 1-ms slots answers at 8 ms.
using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::ask>()
			.Reply<SnippetStatus>()
			.ReplyTimeoutMs(5);
}>;


using SnippetLayer = VUB::RequestsOf<Set, VUB::Handlers<>, VUB::RequestsOptions{.replySlots = 8, .replySlotUs = 1000}>;


static_assert(SnippetLayer::fingerprint == 0x52455131);
