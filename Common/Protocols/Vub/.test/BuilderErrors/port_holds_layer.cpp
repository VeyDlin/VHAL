// expect: VUB: a port holds one hop: a layer above the address is end to end and goes above Address()
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4>>()
		.Port<+[] {
			return Vub::Hop().Layer<TestLayer>().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 3);
