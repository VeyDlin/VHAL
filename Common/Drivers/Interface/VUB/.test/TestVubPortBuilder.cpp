#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Builder.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/Hop.h>
#include <Drivers/Interface/VUB/TestKit/Loopback.h>
#include <Drivers/Interface/VUB/TestKit/Wire.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <tuple>
#include <type_traits>


// Two ports of one link each, after an address: the chain has no link of its own, and each port is one hop.
constexpr auto twoPorts = VUB::Builder()
	.MaxPayload(32)
	.Address<VUB::Address<1, 4>>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
	}>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
	}>();

using Ports = decltype(twoPorts);

// One hop on its own: one block, the link.
// The same hop as a function, for a state that names its make (HopState<Make>) with no port above it. It gives its own payload bound.
constexpr auto MakeOneLink() {
	return VUB::Hop().MaxPayload(32).Link<VUB::PacketEnd<64, 16>>();
}


using OneHop = decltype(MakeOneLink());
constexpr auto oneHopValue = MakeOneLink();


// The ports are not blocks of the chain (option B): the chain's blocks are the address alone, so the blocks keep their indices, and the
// chain counts its ports apart. Each port is one entry of the port tuple, after the address.
void TestPortsAreBlocks() {
	SIM_EXPECT(Ports::count == 1);
	SIM_EXPECT(Ports::Kinds().size() == 1);
	SIM_EXPECT(Ports::Kinds()[0] == VUB::BlockKind::address);
	SIM_EXPECT(Ports::PortCount() == 2);
	SIM_EXPECT(std::tuple_size_v<typename Ports::PortTuple> == 2);
	SIM_EXPECT(std::tuple_size_v<typename Ports::Tuple> == 1);
}


// A hop holds its link; the chain of a hop has no address above it.
void TestHopHoldsOneLink() {
	SIM_EXPECT(OneHop::count == 1);
	SIM_EXPECT(OneHop::AddressCount() == 0);
	SIM_EXPECT(OneHop::PortCount() == 0);
}


// Two ports with link types of their own: a packet end, and a packet end that reports its state.
constexpr auto mixedPorts = VUB::Builder()
	.MaxPayload(32)
	.Address<VUB::Address<1, 4>>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
	}>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16, true>>();
	}>();

using MixedTuple = typename decltype(mixedPorts)::PortTuple;

// The packet bound of the chain with the address header: the bound a port's state takes (design 7.2 B6, as amended by "Ports as built").
constexpr std::size_t topBytes = Ports::PacketBound(twoPorts.settings);
constexpr std::size_t mixedBytes = decltype(mixedPorts)::PacketBound(mixedPorts.settings);
using PortStates = typename VUB::PortStatesOf<typename Ports::PortTuple, topBytes>::type;


// Each port's entry names the function that makes its hop (PortMake), and the state of that port is a HopState of that hop with the
// chain's packet bound, so the two ports hold two different state types with their own link types (design 7.3, option B).
void TestPortStateTypes() {
	using FirstPort = std::tuple_element_t<0, MixedTuple>;
	using SecondPort = std::tuple_element_t<1, MixedTuple>;
	SIM_EXPECT((std::is_same_v<typename VUB::PortStateEntry<FirstPort, mixedBytes>::type, std::tuple<VUB::HopState<FirstPort::BlockType::make, mixedBytes>>>));
	SIM_EXPECT((std::is_same_v<typename VUB::PortStateEntry<SecondPort, mixedBytes>::type, std::tuple<VUB::HopState<SecondPort::BlockType::make, mixedBytes>>>));
	SIM_EXPECT((std::is_same_v<decltype(FirstPort::BlockType::make())::LinkType, VUB::PacketEnd<64, 16>>));
	SIM_EXPECT((std::is_same_v<decltype(SecondPort::BlockType::make())::LinkType, VUB::PacketEnd<64, 16, true>>));
	SIM_EXPECT((!std::is_same_v<VUB::HopState<FirstPort::BlockType::make, mixedBytes>, VUB::HopState<SecondPort::BlockType::make, mixedBytes>>));
}


// A port's state keeps the chain's packet bound, which is larger than its own hop's bound by the address header. A packet link has no
// framing, so its framed bound is the packet bound too.
void TestPortStatesTakeTopBound() {
	SIM_EXPECT(std::tuple_size_v<PortStates> == 2);
	SIM_EXPECT(topBytes > OneHop::PacketBound(oneHopValue.settings));
	using FirstState = std::tuple_element_t<0, PortStates>;
	using SecondState = std::tuple_element_t<1, PortStates>;
	SIM_EXPECT(FirstState::packetBytes == topBytes);
	SIM_EXPECT(FirstState::framedBytes == topBytes);
	SIM_EXPECT(SecondState::packetBytes == topBytes);
}


// A state without a port above it keeps its own chain's bound: HopState<Make> with the default bound is the hop's own packet size.
void TestHopStateDefaultBound() {
	using OwnState = VUB::HopState<&MakeOneLink>;
	SIM_EXPECT(OwnState::packetBytes == decltype(MakeOneLink())::PacketBound(oneHopValue.settings));
}


// The port states are built with their links: each state holds the link it was given, and the two states are of their own types.
void TestPortStatesBuild() {
	VUB::Faults faults;
	VUB::PacketWire<16, 64> wire(faults, 1);
	VUB::PacketEnd<64, 16> firstEnd(wire);
	VUB::PacketEnd<64, 16> secondEnd(wire);
	PortStates states(firstEnd, secondEnd);
	SIM_EXPECT(std::get<0>(states).link == &firstEnd);
	SIM_EXPECT(std::get<1>(states).link == &secondEnd);
	SIM_EXPECT(std::get<0>(states).packetBytes == topBytes);
}


// A chain without ports has no port state: its tuple is empty, so it costs no RAM.
using OneLinkStates = typename VUB::PortStatesOf<typename OneHop::PortTuple, topBytes>::type;
static_assert(std::tuple_size_v<OneLinkStates> == 0);


// The receive handler of the fitting chain below: every chain of the checks takes one.
void FitReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


// A packet of exactly the port's MaxPacket builds: the payload of 59 and the address header of 5 (flags, count, destination, source and the
// mask, which Broadcast reserves) are 64 bytes, the link's largest packet (design 4.8). The check is the one of each port, so it holds for both.
constexpr auto fitPorts = VUB::Builder()
	.MaxPayload(59)
	.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
	}>()
	.Port<+[] {
		return VUB::Hop().Link<VUB::PacketEnd<64, 16>>();
	}>()
	.OnReceive<&FitReceive>();
static_assert(decltype(fitPorts)::Check(fitPorts.settings));


int main() {
	TestPortsAreBlocks();
	TestHopHoldsOneLink();
	TestPortStateTypes();
	TestPortStatesTakeTopBound();
	TestHopStateDefaultBound();
	TestPortStatesBuild();
	return SimFinish("TestVubPortBuilder");
}
