// expect: MaxTransferBytes is over 4 GiB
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


// The sizes and the offsets of a transfer are 32-bit, so a largest transfer of 4 GiB and more is refused.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Requests<Set, Vub::Handlers<>>>().Transfers(1).MaxTransferBytes(0x100000000ULL)
		.Link<Vub::PacketEnd<64, 512>>()
		.MaxPayload(8)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
