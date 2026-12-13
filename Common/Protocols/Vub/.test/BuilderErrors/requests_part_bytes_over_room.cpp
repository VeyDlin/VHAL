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


// Reliable takes 40 bytes of payload below the layer, and the largest part is 32 bytes: the PART of 33 bytes is 41 bytes, one more than the room.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Requests<Set, Vub::Handlers<>>>().Tickets(1).Transfers(1).PartBytes(33)
		.Layer<Vub::ReliableOf<40, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.Link<Vub::PacketEnd<64, 512>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 3);
