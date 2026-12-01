// expect: VUB: an address of width 0 is a chain without .Address
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Address/Address.h>


using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Address<VUB::Address<0, 1>>()
		.Link<VUB::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
