// expect: a link has both SetReceiver and Poll
#include "SnippetSupport.h"


// A packet link that is given a receiver and also polled for packets: two writers of the same receive queue.
struct BothLink {
	static constexpr Vub::LinkTraits traits = Vub::LinkTraits().Framed().MaxPacket(64).FullDuplex();

	void SetReceiver(Vub::Receiver receiver) {
		(void)receiver;
	}

	void Poll(Vub::Receiver receiver) {
		(void)receiver;
	}

	ResultStatus Send(std::span<const uint8> packet) {
		(void)packet;
		return ResultStatus::ok;
	}
};


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Link<BothLink>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 1);
