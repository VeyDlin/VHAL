// expect: a packet is larger than the MaxPacket of a port's link
#include "SnippetSupport.h"
#include <Drivers/Interface/VUB/Address/Address.h>


void SnippetAddressReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


// The packet is the payload of 40 bytes and the address header of 2: 42, and the XOR transform of the port adds 2 more. The port's link
// takes 43, so the copy that the port would forward does not fit it (design 4.8).
using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Address<VUB::Address<1, 4>>()
		.Port<+[] {
			return VUB::Hop().Transform<XorTransform>().Link<VUB::PacketEnd<43, 16>>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<VUB::PacketEnd<43, 16>>();
		}>()
		.MaxPayload(40)
		.OnReceive<&SnippetAddressReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 1);
