// expect: VUB: ReplySlots needs ReplySlotUs, and is 1 to 255
#include <Drivers/Interface/VUB/Requests.h>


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
			.ReplyTimeoutMs(5000);
}>;


// The reply slots are one byte, so more than 255 of them is refused.
using SnippetLayer = VUB::RequestsOf<Set, VUB::Handlers<>, VUB::RequestsOptions{.replySlots = 300, .replySlotUs = 1000}>;


static_assert(SnippetLayer::fingerprint == 0x52455131);
