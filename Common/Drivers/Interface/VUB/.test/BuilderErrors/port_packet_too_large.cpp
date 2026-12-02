// expect: a packet is larger than the MaxPacket of a port's link
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Address/Address.h>


void SnippetAddressReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


// The packet of the chain is the payload of 61 bytes and the address header of 5 (flags, count, destination, source and the mask that
// Broadcast reserves): 66 bytes, more than the port's link of 64 takes. A forwarded packet is that large at most, so the chain is refused
// here (design 4.8).
using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Port<+[] {
			return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(61)
		.OnReceive<&SnippetAddressReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 1);
