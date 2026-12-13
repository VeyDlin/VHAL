// expect: the link must be the last block of the chain
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


void SnippetAddressReceive(const Vub::AddressMeta&, std::span<const uint8>) {
}


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4>>()
		.Port<+[] {
			return Vub::Hop().Transform<XorTransform>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(40)
		.OnReceive<&SnippetAddressReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 1);
