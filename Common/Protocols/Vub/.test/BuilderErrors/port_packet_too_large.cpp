// expect: a packet is larger than the MaxPacket of a port's link
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


void SnippetAddressReceive(const Vub::AddressMeta&, std::span<const uint8>) {
}


// The packet of the chain is the payload of 61 bytes and the address header of 5 (flags, count, destination, source and the mask that
// Broadcast reserves): 66 bytes, more than the port's link of 64 takes. A forwarded packet is that large at most, so the chain is refused
// here (design 4.8).
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4, true, true, true, true, 4>>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.Port<+[] {
			return Vub::Hop().Link<Vub::PacketEnd<64, 16>>();
		}>()
		.MaxPayload(61)
		.OnReceive<&SnippetAddressReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 1);
