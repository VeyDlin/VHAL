#include "Chains.h"
#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A tree of four nodes in a line: A (0x02) - R (0x01) - B (0x03) - C (0x05). R and B forward and keep a route table; A and C are leaves
// with one link. A unicast takes the route that a first packet taught; a broadcast from R reaches A, B and C once; a mask injected at R
// reaches the three nodes whose addresses match it and not A (design 6.1, 9.1 TestVubTreeFour).


// The four handlers keep the deliveries of their own node.
inline uint32 rootDelivered = 0;
inline uint32 middleDelivered = 0;
inline uint32 leafADelivered = 0;
inline uint32 leafCDelivered = 0;
inline VUB::Reach rootReach = VUB::Reach::own;
inline VUB::Reach middleReach = VUB::Reach::own;
inline VUB::Reach leafAReach = VUB::Reach::own;
inline VUB::Reach leafCReach = VUB::Reach::own;


void RootReceive(const VUB::AddressMeta& meta, std::span<const uint8>) {
	rootDelivered++;
	rootReach = meta.reach;
}


void MiddleReceive(const VUB::AddressMeta& meta, std::span<const uint8>) {
	middleDelivered++;
	middleReach = meta.reach;
}


void LeafAReceive(const VUB::AddressMeta& meta, std::span<const uint8>) {
	leafADelivered++;
	leafAReach = meta.reach;
}


void LeafCReceive(const VUB::AddressMeta& meta, std::span<const uint8>) {
	leafCDelivered++;
	leafCReach = meta.reach;
}


// R and B: a count, a broadcast, forwarding and a start count of 4, two packet ports and a route table.
using RootStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, false, 4>>()
		.Routes(4)
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.MaxPayload(8)
		.OnReceive<&RootReceive>()
		.Clock<&TestClock>();
}>;


using MiddleStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, false, 4>>()
		.Routes(4)
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.MaxPayload(8)
		.OnReceive<&MiddleReceive>()
		.Clock<&TestClock>();
}>;


// A and C: a count and a broadcast, no forwarding, one packet link.
using LeafAStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, false, false, 4>>()
		.Link<PacketEnd>()
		.MaxPayload(8)
		.OnReceive<&LeafAReceive>()
		.Clock<&TestClock>();
}>;


using LeafCStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, false, false, 4>>()
		.Link<PacketEnd>()
		.MaxPayload(8)
		.OnReceive<&LeafCReceive>()
		.Clock<&TestClock>();
}>;


// The lines and the nodes: RA joins R's port 0 to A, RB joins R's port 1 to B's port 0, BC joins B's port 1 to C.
struct Tree {
	PacketLine ra{VUB::Faults{}};
	PacketLine rb{VUB::Faults{}};
	PacketLine bc{VUB::Faults{}};
	RootStack root{ra.a, rb.a};
	MiddleStack middle{rb.b, bc.a};
	LeafAStack a{ra.b};
	LeafCStack c{bc.b};


	void Addresses() {
		SIM_EXPECT(root.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
		SIM_EXPECT(middle.SetAddress(VUB::Node<1>{{0x03}}) == ResultStatus::ok);
		SIM_EXPECT(a.SetAddress(VUB::Node<1>{{0x02}}) == ResultStatus::ok);
		SIM_EXPECT(c.SetAddress(VUB::Node<1>{{0x05}}) == ResultStatus::ok);
	}
};


template<typename StackType, std::size_t Port>
struct PortFeed {
	StackType& stack;


	void FeedPacket(std::span<const uint8> packet) {
		stack.template FeedPacket<Port>(packet);
	}
};


template<typename StackType>
struct LeafFeed {
	StackType& stack;


	void FeedPacket(std::span<const uint8> packet) {
		stack.FeedPacket(packet);
	}
};


// Hands every wire's packets to the port at its far end, then runs the four nodes once.
void TreeRound(Tree& tree) {
	LeafFeed<LeafAStack> toA{tree.a};
	PortFeed<RootStack, 0> toRoot0{tree.root};
	PortFeed<MiddleStack, 0> toMiddle0{tree.middle};
	PortFeed<RootStack, 1> toRoot1{tree.root};
	LeafFeed<LeafCStack> toC{tree.c};
	PortFeed<MiddleStack, 1> toMiddle1{tree.middle};

	tree.ra.DeliverToB(toA);
	tree.ra.DeliverToA(toRoot0);
	tree.rb.DeliverToB(toMiddle0);
	tree.rb.DeliverToA(toRoot1);
	tree.bc.DeliverToB(toC);
	tree.bc.DeliverToA(toMiddle1);

	tree.root.Process();
	tree.middle.Process();
	tree.a.Process();
	tree.c.Process();
}


void TreeRounds(Tree& tree, std::size_t rounds) {
	for (std::size_t round = 0; round < rounds; round++) {
		TreeRound(tree);
	}
}


void ResetTreeState() {
	ResetTestState();
	rootDelivered = 0;
	middleDelivered = 0;
	leafADelivered = 0;
	leafCDelivered = 0;
	rootReach = VUB::Reach::own;
	middleReach = VUB::Reach::own;
	leafAReach = VUB::Reach::own;
	leafCReach = VUB::Reach::own;
}


// A sends to R; R learns A on port 0. Then R sends to A: the route makes the packet leave on port 0 only, so B and C see nothing. The
// handler of A gets the packet, and C counts no layer error for a misrouted copy.
void TestAUnicastUsesTheLearnedRoute() {
	ResetTreeState();
	Tree tree;
	tree.Addresses();
	SIM_EXPECT(tree.a.Peers().Add(VUB::Node<1>{{0x01}}).IsOk());

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> first{0x11};
	SIM_EXPECT(tree.a.Send(first, meta) == ResultStatus::ok);
	TreeRounds(tree, 4);
	SIM_EXPECT(rootDelivered == 1);
	SIM_EXPECT(leafADelivered == 0);

	SIM_EXPECT(tree.root.Peers().Add(VUB::Node<1>{{0x02}}).IsOk());
	const std::array<uint8, 1> second{0x22};
	SIM_EXPECT(tree.root.Send(second, meta) == ResultStatus::ok);
	TreeRounds(tree, 4);
	SIM_EXPECT(leafADelivered == 1);
	SIM_EXPECT(middleDelivered == 0);
	SIM_EXPECT(tree.c.Drops().layerError == 0);
	SIM_EXPECT(tree.middle.Drops().layerError == 0);
}


// A broadcast from R goes out on both ports. A delivers it, B delivers it and forwards it to C, C delivers it: each node of the tree
// except the sender gets it once, with the everyone reach.
void TestABroadcastReachesEveryNodeOnce() {
	ResetTreeState();
	Tree tree;
	tree.Addresses();

	VUB::AddressMeta meta;
	meta.reach = VUB::Reach::everyone;
	const std::array<uint8, 1> payload{0x33};
	SIM_EXPECT(tree.root.Send(payload, meta) == ResultStatus::ok);
	TreeRounds(tree, 5);

	SIM_EXPECT(rootDelivered == 0);
	SIM_EXPECT(leafADelivered == 1);
	SIM_EXPECT(middleDelivered == 1);
	SIM_EXPECT(leafCDelivered == 1);
	SIM_EXPECT(leafAReach == VUB::Reach::everyone);
	SIM_EXPECT(middleReach == VUB::Reach::everyone);
	SIM_EXPECT(leafCReach == VUB::Reach::everyone);
}


// A mask injected at R's port 0, with flags bit 0 set, value 0x01 and mask 0x01, matches R (0x01), B (0x03) and C (0x05), and not A
// (0x02). R and B deliver and forward it with the count lowered; C, a leaf, delivers and does not forward; A never sees it.
void TestAMaskReachesTheMatchingNodes() {
	ResetTreeState();
	Tree tree;
	tree.Addresses();

	// Flags 1 (a mask follows), count 4, value 01, src 09, mask 01, payload 77.
	const std::array<uint8, 6> packet{0x01, 0x04, 0x01, 0x09, 0x01, 0x77};
	tree.root.FeedPacket<0>(packet);
	TreeRounds(tree, 6);

	SIM_EXPECT(rootDelivered == 1);
	SIM_EXPECT(middleDelivered == 1);
	SIM_EXPECT(leafCDelivered == 1);
	SIM_EXPECT(leafADelivered == 0);
	SIM_EXPECT(rootReach == VUB::Reach::mask);
	SIM_EXPECT(middleReach == VUB::Reach::mask);
	SIM_EXPECT(leafCReach == VUB::Reach::mask);
	SIM_EXPECT(tree.a.Drops().layerError == 0);
	SIM_EXPECT(tree.root.Drops().layerError == 0);
}


int main() {
	TestAUnicastUsesTheLearnedRoute();
	TestABroadcastReachesEveryNodeOnce();
	TestAMaskReachesTheMatchingNodes();
	return SimFinish("TestVubTreeFour");
}
