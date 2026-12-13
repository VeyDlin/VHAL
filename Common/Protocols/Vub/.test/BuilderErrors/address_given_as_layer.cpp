// expect: VUB: an address block is given with Address<T>(), not Layer<T>()
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Address<1, 4>>()
		.Link<Vub::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
