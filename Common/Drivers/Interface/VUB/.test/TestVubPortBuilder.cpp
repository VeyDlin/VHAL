#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Builder.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/TestKit/Loopback.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


// Two ports of one link each, after an address: the chain has no link of its own, and each port is one hop.
constexpr auto twoPorts = VUB::Builder()
	.Address<VUB::Address<1, 4>>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
	}>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
	}>();

using Ports = decltype(twoPorts);

// One hop on its own: one block, the link.
using OneHop = decltype(VUB::Hop().Link<VUB::PacketEnd<64, 16>>());


// Each port is a block of its own kind, after the address, and the chain counts its ports.
void TestPortsAreBlocks() {
	SIM_EXPECT(Ports::count == 3);
	SIM_EXPECT(Ports::Kinds()[0] == VUB::BlockKind::address);
	SIM_EXPECT(Ports::Kinds()[1] == VUB::BlockKind::port);
	SIM_EXPECT(Ports::Kinds()[2] == VUB::BlockKind::port);
	SIM_EXPECT(Ports::PortCount() == 2);
}


// A hop holds its link; the chain of a hop has no address above it.
void TestHopHoldsOneLink() {
	SIM_EXPECT(OneHop::count == 1);
	SIM_EXPECT(OneHop::AddressCount() == 0);
	SIM_EXPECT(OneHop::PortCount() == 0);
}


int main() {
	TestPortsAreBlocks();
	TestHopHoldsOneLink();
	return SimFinish("TestVubPortBuilder");
}
