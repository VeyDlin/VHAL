// expect: VUB: a port needs an address above it: add Address<...>() before the ports
#include "SnippetSupport.h"


using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Port<+[] {
			return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
