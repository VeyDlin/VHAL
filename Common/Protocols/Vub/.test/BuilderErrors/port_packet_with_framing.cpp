// expect: a packet link takes no framing
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


void SnippetAddressReceive(const Vub::AddressMeta&, std::span<const uint8>) {
}


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4>>()
		.Port<+[] {
			return Vub::Hop().Framing<FlagFraming>().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(40)
		.OnReceive<&SnippetAddressReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 1);
