// expect: a port needs a link: the hop's chain ends with Link<Type>()
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Address/Address.h>


void SnippetAddressReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Address<VUB::Address<1, 4>>()
		.Port<+[] {
			return VUB::Hop();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(40)
		.OnReceive<&SnippetAddressReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 1);
