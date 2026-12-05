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


// Three nodes wired into a ring by mistake. Every forward takes one count, so a packet with an unknown destination ends at count 0, and
// that end is the only thing counted (design 6.3, item I). A mask or a broadcast at count 0 is delivered once and ends. The table and
// the counts here are written by hand from the wire rules of section 3.1 and 3.2.


// The handler keeps the number of deliveries, the reach and the last payload.
inline uint32 ringDelivered = 0;
inline VUB::Reach ringLastReach = VUB::Reach::own;
inline uint8 ringLastPeer = 255;
inline uint8 ringLastPayload = 0;


void RingReceive(const VUB::AddressMeta& meta, std::span<const uint8> payload) {
	ringDelivered++;
	ringLastReach = meta.reach;
	ringLastPeer = meta.peer;
	ringLastPayload = payload.empty() ? 0 : payload[0];
}


// The ring nodes: A on 0x01, B on 0x02, C on 0x03. Each has a count, a broadcast, forwarding, no learning and a start count of 1, two
// packet ports and no route table, so a packet that is not for the node goes to every port but the one it came in on.
using RingStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, false, 1>>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.MaxPayload(8)
		.OnReceive<&RingReceive>()
		.Clock<&TestClock>();
}>;


// The links of the ring: AB joins A's port 0 to B's port 0, BC joins B's port 1 to C's port 0, and CA joins C's port 1 to A's port 1.
struct Ring {
	PacketLine ab{VUB::Faults{}};
	PacketLine bc{VUB::Faults{}};
	PacketLine ca{VUB::Faults{}};
	RingStack a{ab.a, ca.b};
	RingStack b{ab.b, bc.a};
	RingStack c{bc.b, ca.a};


	void Address() {
		SIM_EXPECT(a.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
		SIM_EXPECT(b.SetAddress(VUB::Node<1>{{0x02}}) == ResultStatus::ok);
		SIM_EXPECT(c.SetAddress(VUB::Node<1>{{0x03}}) == ResultStatus::ok);
	}
};


// Feeds the packets of one line end to one port of a node.
template<typename StackType, std::size_t Port>
struct RingFeed {
	StackType& stack;


	void FeedPacket(std::span<const uint8> packet) {
		stack.template FeedPacket<Port>(packet);
	}
};


// A cycle of three nodes with four links: A and B are joined twice, B and C once, and C and A once. A and B have three ports and C has
// two, so every node but C has a third port to forward a copy out of. The nodes have a start count of 2.
using CycleStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, false, 2>>()
		.Port<+[] {
			return VUB::Hop().SendQueue(8).Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().SendQueue(8).Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().SendQueue(8).Link<PacketEnd>();
		}>()
		.MaxPayload(8)
		.OnReceive<&RingReceive>()
		.Clock<&TestClock>();
}>;


// The third node of the cycle has two ports, so it forwards a copy out of its one other port only.
using CycleTwoStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, false, 2>>()
		.Port<+[] {
			return VUB::Hop().SendQueue(8).Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().SendQueue(8).Link<PacketEnd>();
		}>()
		.MaxPayload(8)
		.OnReceive<&RingReceive>()
		.Clock<&TestClock>();
}>;


// The four-link cycle: two links join A and B, one joins B and C, and one joins C and A. A has ports 0 and 1 to B and port 2 to C; B
// has ports 0 and 1 to A and port 2 to C; C has port 0 to B and port 1 to A.
struct Cycle {
	PacketLine abOne{VUB::Faults{}};
	PacketLine abTwo{VUB::Faults{}};
	PacketLine bc{VUB::Faults{}};
	PacketLine ca{VUB::Faults{}};
	CycleStack a{abOne.a, abTwo.a, ca.b};
	CycleStack b{abOne.b, abTwo.b, bc.a};
	CycleTwoStack c{bc.b, ca.a};


	void Address() {
		SIM_EXPECT(a.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
		SIM_EXPECT(b.SetAddress(VUB::Node<1>{{0x02}}) == ResultStatus::ok);
		SIM_EXPECT(c.SetAddress(VUB::Node<1>{{0x03}}) == ResultStatus::ok);
	}
};


// Hands every link's packets to both port ends, then runs the three nodes once.
void CycleRound(Cycle& cycle) {
	RingFeed<CycleStack, 0> toA0{cycle.a};
	RingFeed<CycleStack, 1> toA1{cycle.a};
	RingFeed<CycleStack, 2> toA2{cycle.a};
	RingFeed<CycleStack, 0> toB0{cycle.b};
	RingFeed<CycleStack, 1> toB1{cycle.b};
	RingFeed<CycleStack, 2> toB2{cycle.b};
	RingFeed<CycleTwoStack, 0> toC0{cycle.c};
	RingFeed<CycleTwoStack, 1> toC1{cycle.c};

	cycle.abOne.DeliverToA(toA0);
	cycle.abOne.DeliverToB(toB0);
	cycle.abTwo.DeliverToA(toA1);
	cycle.abTwo.DeliverToB(toB1);
	cycle.bc.DeliverToA(toB2);
	cycle.bc.DeliverToB(toC0);
	cycle.ca.DeliverToA(toC1);
	cycle.ca.DeliverToB(toA2);

	cycle.a.Process();
	cycle.b.Process();
	cycle.c.Process();
}


void CycleRounds(Cycle& cycle, std::size_t rounds) {
	for (std::size_t round = 0; round < rounds; round++) {
		CycleRound(cycle);
	}
}


// Hands every wire's packets to the port at its far end, then runs the three nodes once.
void RingRound(Ring& ring) {
	RingFeed<RingStack, 0> toA0{ring.a};
	RingFeed<RingStack, 0> toB0{ring.b};
	RingFeed<RingStack, 1> toB1{ring.b};
	RingFeed<RingStack, 0> toC0{ring.c};
	RingFeed<RingStack, 1> toC1{ring.c};
	RingFeed<RingStack, 1> toA1{ring.a};

	ring.ab.DeliverToA(toA0);
	ring.ab.DeliverToB(toB0);
	ring.bc.DeliverToA(toB1);
	ring.bc.DeliverToB(toC0);
	ring.ca.DeliverToA(toC1);
	ring.ca.DeliverToB(toA1);

	ring.a.Process();
	ring.b.Process();
	ring.c.Process();
}


void RingRounds(Ring& ring, std::size_t rounds) {
	for (std::size_t round = 0; round < rounds; round++) {
		RingRound(ring);
	}
}


void ResetRingState() {
	ResetTestState();
	ringDelivered = 0;
	ringLastReach = VUB::Reach::own;
	ringLastPeer = 255;
	ringLastPayload = 0;
}


// A node's own send in the ring starts with count 1 and floods both ways. B and C receive it with count 1, take one count and forward
// with 0 to the other node; those two copies end at B and at C as count-0 packets with an unknown destination. So each direction has one
// end at count 0: B drops one and C drops one, counted as layerError; nothing is delivered and A counts nothing.
void TestOwnSendFloodsBothWaysAndEndsAtCountZero() {
	ResetRingState();
	Ring ring;
	ring.Address();
	SIM_EXPECT(ring.a.Peers().Add(VUB::Node<1>{{0x07}}).IsOk());

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0x11};
	SIM_EXPECT(ring.a.Send(payload, meta) == ResultStatus::ok);
	RingRounds(ring, 4);

	SIM_EXPECT(ringDelivered == 0);
	SIM_EXPECT(ring.a.Drops().layerError == 0);
	SIM_EXPECT(ring.b.Drops().layerError == 1);
	SIM_EXPECT(ring.c.Drops().layerError == 1);
	SIM_EXPECT(ring.a.Drops().forward.forwardEncodeError == 0);
	SIM_EXPECT(ring.a.Drops().forward.forwardTooLong == 0);
	SIM_EXPECT(ring.b.Drops().forward.forwardTooLong == 0);

	// The run has ended: two more rounds move nothing and count nothing.
	RingRounds(ring, 2);
	SIM_EXPECT(ringDelivered == 0);
	SIM_EXPECT(ring.b.Drops().layerError == 1);
	SIM_EXPECT(ring.c.Drops().layerError == 1);
}


// A packet from outside the ring, with count 4, enters at A and goes round: A takes one count (3) and forwards to C; C takes one (2) and
// forwards to B; B takes one (1) and forwards to A; A takes the last one (0) and forwards to C. C reads a count-0 packet with an unknown
// destination and drops it: that one end is the only layerError in the ring, and nothing is delivered.
void TestAnInjectedPacketEndsOnceAtCountZero() {
	ResetRingState();
	Ring ring;
	ring.Address();

	// Flags 0, count 4, dst 07, src 09, payload 55.
	const std::array<uint8, 5> packet{0x00, 0x04, 0x07, 0x09, 0x55};
	ring.a.FeedPacket<0>(packet);
	RingRounds(ring, 8);

	SIM_EXPECT(ringDelivered == 0);
	SIM_EXPECT(ring.a.Drops().layerError == 0);
	SIM_EXPECT(ring.b.Drops().layerError == 0);
	SIM_EXPECT(ring.c.Drops().layerError == 1);

	RingRounds(ring, 2);
	SIM_EXPECT(ringDelivered == 0);
	SIM_EXPECT(ring.c.Drops().layerError == 1);
}


// A mask packet at count 0 matches B's own address (0x02 & 0xF0 == 0x00 & 0xF0): it is delivered once with the mask reach and is not
// forwarded, since a count of 0 only stops forwarding. Nothing is counted.
void TestMaskAtCountZeroIsDeliveredOnceAndEnds() {
	ResetRingState();
	Ring ring;
	ring.Address();

	// Flags 1 (a mask follows), count 0, dst 00, src 09, mask F0, payload 77.
	const std::array<uint8, 6> packet{0x01, 0x00, 0x00, 0x09, 0xF0, 0x77};
	ring.b.FeedPacket<0>(packet);
	RingRounds(ring, 4);

	SIM_EXPECT(ringDelivered == 1);
	SIM_EXPECT(ringLastReach == VUB::Reach::mask);
	SIM_EXPECT(ringLastPayload == 0x77);
	SIM_EXPECT(ring.a.Drops().layerError == 0);
	SIM_EXPECT(ring.b.Drops().layerError == 0);
	SIM_EXPECT(ring.c.Drops().layerError == 0);

	// No copy was forwarded and nothing is left in a queue: two more rounds change nothing.
	RingRounds(ring, 2);
	SIM_EXPECT(ringDelivered == 1);
	SIM_EXPECT(ring.b.Drops().layerError == 0);
}


// A broadcast at count 0 is delivered once with the everyone reach and is not forwarded. Nothing is counted.
void TestBroadcastAtCountZeroIsDeliveredOnceAndEnds() {
	ResetRingState();
	Ring ring;
	ring.Address();

	// Flags 0, count 0, dst FF, src 09, payload 66.
	const std::array<uint8, 5> packet{0x00, 0x00, 0xFF, 0x09, 0x66};
	ring.b.FeedPacket<0>(packet);
	RingRounds(ring, 4);

	SIM_EXPECT(ringDelivered == 1);
	SIM_EXPECT(ringLastReach == VUB::Reach::everyone);
	SIM_EXPECT(ringLastPayload == 0x66);
	SIM_EXPECT(ring.a.Drops().layerError == 0);
	SIM_EXPECT(ring.b.Drops().layerError == 0);
	SIM_EXPECT(ring.c.Drops().layerError == 0);

	RingRounds(ring, 2);
	SIM_EXPECT(ringDelivered == 1);
	SIM_EXPECT(ring.b.Drops().layerError == 0);
}


// A packet from outside the cycle enters at A with count 2. A is not the destination, so it forwards the packet to its other two
// ports; B, on three ports, forwards its copy to its other two ports; C, on two ports, forwards its copy to its other port. The three
// copies that reach count 0 are not for a node and cannot be forwarded, so each ends as one layerError at the node it reached: A, B
// and C count one each, and nothing is delivered. The run ends there: two more rounds move nothing.
void TestFourLinkCycleMultipliesCopiesUpToTheCount() {
	ResetRingState();
	Cycle cycle;
	cycle.Address();

	// Flags 0, count 2, dst 07, src 09 (outside the cycle), payload 55.
	const std::array<uint8, 5> packet{0x00, 0x02, 0x07, 0x09, 0x55};
	cycle.a.FeedPacket<0>(packet);
	CycleRounds(cycle, 4);

	SIM_EXPECT(ringDelivered == 0);
	SIM_EXPECT(cycle.a.Drops().layerError == 1);
	SIM_EXPECT(cycle.b.Drops().layerError == 1);
	SIM_EXPECT(cycle.c.Drops().layerError == 1);

	CycleRounds(cycle, 2);
	SIM_EXPECT(ringDelivered == 0);
	SIM_EXPECT(cycle.a.Drops().layerError == 1);
	SIM_EXPECT(cycle.b.Drops().layerError == 1);
	SIM_EXPECT(cycle.c.Drops().layerError == 1);
}


int main() {
	TestOwnSendFloodsBothWaysAndEndsAtCountZero();
	TestAnInjectedPacketEndsOnceAtCountZero();
	TestMaskAtCountZeroIsDeliveredOnceAndEnds();
	TestBroadcastAtCountZeroIsDeliveredOnceAndEnds();
	TestFourLinkCycleMultipliesCopiesUpToTheCount();
	return SimFinish("TestVubRing");
}
