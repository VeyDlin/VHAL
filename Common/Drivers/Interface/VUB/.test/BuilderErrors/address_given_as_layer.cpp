// expect: VUB: an address block is given with Address<T>(), not Layer<T>()
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Address/Address.h>


using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<VUB::Address<1, 4>>()
		.Link<VUB::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
