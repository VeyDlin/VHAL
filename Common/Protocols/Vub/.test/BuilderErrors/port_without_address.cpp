// expect: VUB: a port needs an address above it: add Address<...>() before the ports
#include "SnippetSupport.h"


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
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


static_assert(Stack::count == 2);
