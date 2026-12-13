// expect: VUB: an address is at most 12 bytes
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<13, 4>>()
		.Link<Vub::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
