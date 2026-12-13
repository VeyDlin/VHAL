// expect: Forward() needs two or more ports
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


void SnippetAddressReceive(const Vub::AddressMeta&, std::span<const uint8>) {
}


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4, true, false, true>>()
		.Link<Vub::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetAddressReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
