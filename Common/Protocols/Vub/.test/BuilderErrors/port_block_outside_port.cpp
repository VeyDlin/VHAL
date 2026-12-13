// expect: with Port blocks, a transform and a framing go into a port
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


void SnippetAddressReceive(const Vub::AddressMeta&, std::span<const uint8>) {
}


// A transform below the address belongs to a hop. With ports, it goes into one of their hops, not into the chain above them.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4>>()
		.Transform<XorTransform>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(40)
		.OnReceive<&SnippetAddressReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
