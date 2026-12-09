// expect: VUB: TransferCrcEngine needs TransferCrc before it in the chain: the CRC of the transfers is off
#include "SnippetSupport.h"
#include <Protocols/VUB/Requests.h>


enum class SnippetStatus : uint8 {
	done = 0
};


enum class SnippetCommand : uint8 {
	stop = 0x13
};


using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::stop>()
			.Reply<SnippetStatus>()
			.ReplyTimeoutMs(2000);
}>;


// The engine of the transfer CRC names an engine of a CRC that is off: the step is refused, since TransferCrc comes after it in the chain.
using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<VUB::Requests<Set, VUB::Handlers<>>>().Transfers(1).TransferCrcEngine(VUB::CrcEngine::table).TransferCrc()
		.Link<VUB::PacketEnd<64, 512>>()
		.MaxPayload(8)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


inline void BuildStack(VUB::PacketEnd<64, 512>& link) {
	Stack stack(link);
	(void)stack;
}
