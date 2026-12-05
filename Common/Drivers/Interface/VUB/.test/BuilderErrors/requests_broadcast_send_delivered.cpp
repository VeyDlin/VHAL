// expect: VUB: a delivered command has no outcome on a broadcast: call Fire, not Send
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Requests.h>
#include <span>


enum class SnippetCommand : uint8 {
	stop = 0x13
};


// A broadcast command that is delivered: a broadcast has no delivery, so Send has no outcome to report.
using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::stop>()
			.NoReply()
			.Broadcastable();
}>;


using SnippetLayer = VUB::RequestsOf<Set, VUB::Handlers<>, VUB::RequestsOptions{.open = 1}>;


void OnStop(ResultStatus) {
}


ResultStatus SnippetSend(void*, std::span<const uint8>, const VUB::Meta&) {
	return ResultStatus::ok;
}


// The Send of the delivered broadcast command is the failing call.
void SnippetCall(SnippetLayer& layer) {
	VUB::Outbox outbox(nullptr, &SnippetSend, nullptr, nullptr);
	SnippetLayer::Handle handle(layer, outbox);
	layer.SetSession(1);
	(void)handle.template Send<SnippetCommand::stop, &OnStop>(VUB::NoBody{});
}
