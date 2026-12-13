// expect: a transfer's packet is larger than the room below the requests layer
#include "SnippetSupport.h"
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


// A part of 100 bytes and its header is 108 bytes, but the link carries 64.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Requests<Set, Vub::Handlers<>>>().Transfers(1).PartBytes(100)
		.Link<Vub::PacketEnd<64, 512>>()
		.MaxPayload(8)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
