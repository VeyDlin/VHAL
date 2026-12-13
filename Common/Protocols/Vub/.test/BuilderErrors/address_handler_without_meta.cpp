// expect: a chain with an address block takes the handler OnReceive<&Fn>(const AddressMeta&, span)
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4>>()
		.Link<Vub::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
