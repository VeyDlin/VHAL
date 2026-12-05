// expect: a chain with an address block takes the handler OnReceive<&Fn>(const AddressMeta&, span)
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Address/Address.h>


using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Address<VUB::Address<1, 4>>()
		.Link<VUB::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
