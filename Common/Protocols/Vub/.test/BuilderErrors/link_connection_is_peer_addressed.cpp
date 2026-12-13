// expect: VUB: a link with ConnectionIsPeer() on a chain with an address block or ports
#include "SnippetSupport.h"
#include <Protocols/Vub/Address/Address.h>


// A packet link whose connections are peers: the trait is refused on a chain that keeps its peers by an address block.
struct PeerPacketEnd : Vub::PacketEnd<64, 16> {
	static constexpr Vub::LinkTraits traits = Vub::LinkTraits().Framed().MaxPacket(64).FullDuplex().ConnectionIsPeer();
};


// A chain with an address block hands its packets to a handler that takes the sender.
inline void PeerReceive(const Vub::AddressMeta&, std::span<const uint8>) {
}


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Address<Vub::Address<1, 4>>()
		.Link<PeerPacketEnd>()
		.MaxPayload(40)
		.OnReceive<&PeerReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
