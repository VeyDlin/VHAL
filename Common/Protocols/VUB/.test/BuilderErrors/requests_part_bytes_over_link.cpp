// expect: a transfer's packet is larger than the room below the requests layer
#include "SnippetSupport.h"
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


// A part of 100 bytes and its header is 108 bytes, but the link carries 64.
using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<VUB::Requests<Set, VUB::Handlers<>>>().Transfers(1).PartBytes(100)
		.Link<VUB::PacketEnd<64, 512>>()
		.MaxPayload(8)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
