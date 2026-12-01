#include "SimCheck.h"
#include "Chains.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Builder.h>
#include <Drivers/Interface/VUB/Layer/Reliable.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


// A Reliable layer with two records on an address block of two peers is a chain the builder accepts: the layer is peer-aware (it keeps a
// record per peer and a ResetPeer), its peer count is the block's, and the stack is built with the address block's meta. The layer's
// behaviour per peer is in TestVubReliablePeers.cpp; this test checks that the chain builds.


void AddressedReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


using AddressedReliable = VUB::ReliableOf<40, 4, false, 2, VUB::ReliableOptions<40, 4>{}, VUB::AddressMeta>;


using AddressedStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<AddressedReliable>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(40)
		.Address<VUB::Address<1, 2>>()
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&AddressedReceive>()
		.Clock<&TestClock>();
}>;


static_assert(AddressedStack::count == 3);
static_assert(AddressedReliable::perPeer);
static_assert(!VUB::Reliable::perPeer);


int main() {
	return SimFinish("TestVubReliableAddressed");
}
