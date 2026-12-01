#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Builder.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/Hop.h>
#include <Drivers/Interface/VUB/TestKit/Loopback.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <tuple>
#include <type_traits>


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


// Two ports with link types of their own: a packet end, and a packet end that reports its state.
constexpr auto mixedPorts = VUB::Builder()
	.Address<VUB::Address<1, 4>>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
	}>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16, true>>();
	}>();

using MixedTuple = typename decltype(mixedPorts)::Tuple;


// Each port's entry names the function that makes its hop (PortMake), and the state of that port is a HopState of that hop, so the
// two ports hold two different state types with their own link types (design 7.3, option B). The state is named here, not built: a
// HopState needs the chain's packet size, which a hop does not carry (see the report of this step).
void TestPortStateTypes() {
	using FirstPort = std::tuple_element_t<1, MixedTuple>;
	using SecondPort = std::tuple_element_t<2, MixedTuple>;
	SIM_EXPECT((std::is_same_v<typename VUB::PortStateEntry<FirstPort>::type, std::tuple<VUB::HopState<FirstPort::BlockType::make>>>));
	SIM_EXPECT((std::is_same_v<typename VUB::PortStateEntry<SecondPort>::type, std::tuple<VUB::HopState<SecondPort::BlockType::make>>>));
	SIM_EXPECT((std::is_same_v<decltype(FirstPort::BlockType::make())::LinkType, VUB::PacketEnd<64, 16>>));
	SIM_EXPECT((std::is_same_v<decltype(SecondPort::BlockType::make())::LinkType, VUB::PacketEnd<64, 16, true>>));
	SIM_EXPECT((!std::is_same_v<VUB::HopState<FirstPort::BlockType::make>, VUB::HopState<SecondPort::BlockType::make>>));
}


// A chain without ports has no port state: its tuple is empty, so it costs no RAM.
using OneLinkStates = typename VUB::PortStatesOf<typename OneHop::Tuple>::type;
static_assert(std::tuple_size_v<OneLinkStates> == 0);


int main() {
	TestPortsAreBlocks();
	TestHopHoldsOneLink();
	TestPortStateTypes();
	return SimFinish("TestVubPortBuilder");
}
