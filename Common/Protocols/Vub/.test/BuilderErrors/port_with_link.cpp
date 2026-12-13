// expect: VUB: a chain has a Link and Port blocks: the link goes into a port
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4>>()
		.Link<Vub::PacketEnd<64, 16>>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 4);
