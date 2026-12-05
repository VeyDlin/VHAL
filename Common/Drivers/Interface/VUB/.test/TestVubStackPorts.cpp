#include "Chains.h"
#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A stack with two ports (design 4.2 to 4.4, 3.2 rows 5 to 8). Each port is one packet link, and the packets carry the address header
// of the design (3.1): flags, then the count, the destination, the source, and the payload. The far end of each port is a line end the
// test reads and writes. A packet from port 0 to an address that was learned on port 1 arrives on port 1 only. An unknown unicast and a
// broadcast from port 0 go to every other port, which is port 1 here; the arrival port never gets its own packet back.


// The handler of the stack: it keeps the last packet it was given, with the peer and the reach the walk set.
inline uint32 portsDelivered = 0;
inline uint8 portsLastPeer = 255;
inline VUB::Reach portsLastReach = VUB::Reach::own;
inline uint8 portsLastPayload = 0;


void PortsReceive(const VUB::AddressMeta& meta, std::span<const uint8> payload) {
	portsDelivered++;
	portsLastPeer = meta.peer;
	portsLastReach = meta.reach;
	portsLastPayload = payload.empty() ? 0 : payload[0];
}


// Two ports, one address of width 1 with four entries, and the header options: a count (Ttl), a broadcast (Broadcast), forwarding,
// learning of unknown sources, and an own packet's count of 4. The route table keeps eight routes.
using PortsStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Routes(8)
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.MaxPayload(32)
		.OnReceive<&PortsReceive>()
		.Clock<&TestClock>();
}>;


// The same chain with a route idle time of 1 ms: a route not heard for 1000 microseconds is gone (design 4.2, the clock is microseconds).
using IdlePortsStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Routes(8)
		.RouteIdleMs(1)
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.MaxPayload(32)
		.OnReceive<&PortsReceive>()
		.Clock<&TestClock>();
}>;


// The same chain with ports that report their link state, as a USB link does: each port's state is sampled and applied on its own, and
// WhileDown(Fail) is allowed because the ports can see a link go down (design 4.7).
using ReportingPortsStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Routes(8)
		.WhileDown(VUB::Down::Fail)
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.MaxPayload(32)
		.OnReceive<&PortsReceive>()
		.Clock<&TestClock>();
}>;


// The same chain with the default Wait policy: an application packet sent while every port is down waits on port 0.
using WaitingReportingPortsStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Routes(8)
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.MaxPayload(32)
		.OnReceive<&PortsReceive>()
		.Clock<&TestClock>();
}>;


// An address block with the optional PortDown hook: the stack calls it when a port's link goes down. The built-in Address lacks the
// member, so a chain on it keeps no code for the hook.
class PortDownBlock : public VUB::Address<1, 4, true, true, true, true, 4> {
public:
	void PortDown(uint8 port) {
		lastPort = port;
		downCount++;
	}


	uint8 lastPort = 255;
	uint32 downCount = 0;
};


static_assert(VUB::HasPortDown<PortDownBlock>);
static_assert(!VUB::HasPortDown<VUB::Address<1, 4>>);


// Two reporting ports on the block with the hook.
using HookedPortsStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<PortDownBlock>()
		.Routes(8)
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.MaxPayload(32)
		.OnReceive<&PortsReceive>()
		.Clock<&TestClock>();
}>;


// A layer that records each OnLink it is told, with the port index of a chain with ports. Every layer of an addressed chain keeps state
// per peer and resets a freed peer.
template<typename MetaType>
struct PortWatchOf {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x50575448;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool perPeer = true;


	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}


	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}


	void Process(uint32, const VUB::OutboxOf<MetaType>&) {
	}


	void OnLink(uint8 port, bool up, uint32) {
		lastPort = port;
		lastUp = up;
		if (!up) {
			downs++;
		}
	}


	void ResetPeer(uint8) {
	}


	uint8 lastPort = 255;
	bool lastUp = false;
	uint32 downs = 0;
};


using PortWatch = PortWatchOf<VUB::AddressMeta>;


// The watched chain: the layer above the address, two reporting ports below it.
using WatchedPortsStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<PortWatch>()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Routes(8)
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.MaxPayload(32)
		.OnReceive<&PortsReceive>()
		.Clock<&TestClock>();
}>;


// The two lines of the ports: the stack's end of each is its link, and the test drives the other end.
struct PortLinkPair {
	PacketLine first{VUB::Faults{}};
	PacketLine second{VUB::Faults{}};
};


// The far end of a port: it keeps the first packet it is given and counts the rest.
struct PortsSink {
	std::array<uint8, 16> first{};
	std::size_t firstLength = 0;
	std::size_t packetCount = 0;


	void Feed(uint8) {
	}


	void FeedPacket(std::span<const uint8> packet) {
		if (packetCount == 0) {
			firstLength = packet.size();
			for (std::size_t index = 0; index < packet.size() && index < first.size(); index++) {
				first[index] = packet[index];
			}
		}

		packetCount++;
	}
};


// The sink of a line end that feeds the stack's port: the packets the far end sent arrive at that port.
template<typename StackType>
struct PortsFeed {
	StackType& stack;
	std::size_t port;


	void Feed(uint8) {
	}


	void FeedPacket(std::span<const uint8> packet) {
		if (port == 0) {
			stack.template FeedPacket<0>(packet);
		} else {
			stack.template FeedPacket<1>(packet);
		}
	}
};


// Whether the sink holds exactly one packet, and its bytes are the ones given.
template<std::size_t Size>
bool IsOnePacket(const PortsSink& sink, const std::array<uint8, Size>& bytes) {
	if (sink.packetCount != 1 || sink.firstLength != Size) {
		return false;
	}

	for (std::size_t index = 0; index < Size; index++) {
		if (sink.first[index] != bytes[index]) {
			return false;
		}
	}

	return true;
}


void ResetPortsState() {
	ResetTestState();
	portsDelivered = 0;
	portsLastPeer = 255;
	portsLastReach = VUB::Reach::own;
	portsLastPayload = 0;
}


// A node 0x01 with two ports. Node 0x05 sends to 0x01 on port 1: the block learns it (peer 0), and the route table learns that 0x05 is
// on port 1. Then a packet from port 0 to 0x05 (count 4) is forwarded to port 1 only, with its count lowered to 3 (rows 8 and 4.3).
void TestRoutedPacketArrivesOnTheLearnedPortOnly() {
	ResetPortsState();
	PortLinkPair ports;
	PortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	// Node 0x05 is on port 1: its packet to 0x01 is own (row 5), learned, and its payload reaches the handler with that peer.
	testNowUs = 1000;
	const std::array<uint8, 5> fromFive{0x00, 0x04, 0x01, 0x05, 0xA1};
	SIM_EXPECT(ports.second.b.Send(fromFive) == ResultStatus::ok);
	PortsFeed secondFeed{stack, 1};
	ports.second.DeliverToA(secondFeed);
	stack.Process();
	SIM_EXPECT(portsDelivered == 1);
	SIM_EXPECT(portsLastPeer == 0);
	SIM_EXPECT(portsLastReach == VUB::Reach::own);
	SIM_EXPECT(portsLastPayload == 0xA1);

	// From port 0 to 0x05, count 4: forward, through the route to port 1. Port 0 gets no copy, and the handler gets nothing.
	testNowUs = 2000;
	const std::array<uint8, 5> toFive{0x00, 0x04, 0x05, 0x02, 0xB2};
	SIM_EXPECT(ports.first.b.Send(toFive) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	ports.first.DeliverToA(firstFeed);
	PortsSink atFirst;
	PortsSink atSecond;
	stack.Process();
	ports.first.DeliverToB(atFirst);
	ports.second.DeliverToB(atSecond);
	const std::array<uint8, 5> forwarded{0x00, 0x03, 0x05, 0x02, 0xB2};
	SIM_EXPECT(atFirst.packetCount == 0);
	SIM_EXPECT(IsOnePacket(atSecond, forwarded));
	SIM_EXPECT(portsDelivered == 1);
}


// A packet with count 255 on a node with TtlStart 4 is forwarded with 3: the forwarder lowers the count to its own start value before
// the hop, so a received header cannot buy more hops than this node's configuration allows (security finding of the forwarding commit).
// The destination 0x05 was learned on port 1, so the copy goes there only.
void TestForwardClampsCountToTheNodesStart() {
	ResetPortsState();
	PortLinkPair ports;
	PortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	testNowUs = 1000;
	const std::array<uint8, 5> fromFive{0x00, 0x04, 0x01, 0x05, 0xA1};
	SIM_EXPECT(ports.second.b.Send(fromFive) == ResultStatus::ok);
	PortsFeed secondFeed{stack, 1};
	ports.second.DeliverToA(secondFeed);
	stack.Process();

	testNowUs = 2000;
	const std::array<uint8, 5> high{0x00, 0xFF, 0x05, 0x02, 0xBB};
	SIM_EXPECT(ports.first.b.Send(high) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	ports.first.DeliverToA(firstFeed);
	PortsSink atSecond;
	stack.Process();
	ports.second.DeliverToB(atSecond);
	const std::array<uint8, 5> forwarded{0x00, 0x03, 0x05, 0x02, 0xBB};
	SIM_EXPECT(IsOnePacket(atSecond, forwarded));
}


// A fresh route stays on its port when the same source arrives on another port, and it moves once the idle time has passed (security
// finding of the forwarding commit). The route's port is read from the port an own packet leaves on.
void TestFreshRouteStaysUntilIdle() {
	ResetPortsState();
	PortLinkPair ports;
	IdlePortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	// 0x05 is heard on port 1.
	testNowUs = 1000;
	const std::array<uint8, 5> fromFive{0x00, 0x04, 0x01, 0x05, 0xA1};
	SIM_EXPECT(ports.second.b.Send(fromFive) == ResultStatus::ok);
	PortsFeed secondFeed{stack, 1};
	ports.second.DeliverToA(secondFeed);
	stack.Process();

	// 500 microseconds later the same source arrives on port 0: the route is fresh and stays on port 1.
	testNowUs = 1500;
	SIM_EXPECT(ports.first.b.Send(fromFive) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	ports.first.DeliverToA(firstFeed);
	stack.Process();

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0xE5};
	ports.first.a.StartRound(4);
	ports.second.a.StartRound(4);
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	PortsSink atFirst;
	PortsSink atSecond;
	ports.first.DeliverToB(atFirst);
	ports.second.DeliverToB(atSecond);
	SIM_EXPECT(atFirst.packetCount == 0);
	SIM_EXPECT(atSecond.packetCount == 1);

	// 1500 microseconds after it was heard the route has gone: the same arrival on port 0 moves it there.
	testNowUs = 2500;
	SIM_EXPECT(ports.first.b.Send(fromFive) == ResultStatus::ok);
	ports.first.DeliverToA(firstFeed);
	stack.Process();
	ports.first.a.StartRound(4);
	ports.second.a.StartRound(4);
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	PortsSink atFirstAgain;
	PortsSink atSecondAgain;
	ports.first.DeliverToB(atFirstAgain);
	ports.second.DeliverToB(atSecondAgain);
	SIM_EXPECT(atFirstAgain.packetCount == 1);
	SIM_EXPECT(atSecondAgain.packetCount == 0);
}


// Each port has its own link state: taking the link of port 1 down leaves port 0 up, counts the fall once on port 1, and the state comes
// back when the link does (design 4.7).
void TestPerPortLinkState() {
	ResetPortsState();
	ReportingPacketLine first{VUB::Faults{}};
	ReportingPacketLine second{VUB::Faults{}};
	ReportingPortsStack stack(first.a, second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	stack.Process();
	SIM_EXPECT(stack.LinkUp<0>());
	SIM_EXPECT(stack.LinkUp<1>());

	second.SetLinkUp(false);
	testNowUs = 100;
	stack.Process();
	SIM_EXPECT(stack.LinkUp<0>());
	SIM_EXPECT(!stack.LinkUp<1>());
	SIM_EXPECT(stack.LinkDowns<1>() == 1);
	SIM_EXPECT(stack.LinkDowns<0>() == 0);

	second.SetLinkUp(true);
	testNowUs = 200;
	stack.Process();
	SIM_EXPECT(stack.LinkUp<1>());
}


// A link that goes down takes the routes of its port with it (design 4.7): an own packet for the peer, whose route was on the down port,
// now goes to every port that is up, so port 0 gets it, which it did not while the route lived on port 1.
void TestPortDownClearsItsRoutes() {
	ResetPortsState();
	ReportingPacketLine first{VUB::Faults{}};
	ReportingPacketLine second{VUB::Faults{}};
	ReportingPortsStack stack(first.a, second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	stack.Process();

	// 0x05 is heard on port 1: its route is learned there.
	testNowUs = 1000;
	const std::array<uint8, 5> fromFive{0x00, 0x04, 0x01, 0x05, 0xA1};
	SIM_EXPECT(second.b.Send(fromFive) == ResultStatus::ok);
	PortsFeed secondFeed{stack, 1};
	second.DeliverToA(secondFeed);
	stack.Process();

	// The link of port 1 goes down, and Process clears the route.
	second.SetLinkUp(false);
	testNowUs = 2000;
	stack.Process();
	SIM_EXPECT(!stack.LinkUp<1>());

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0xE5};
	first.a.StartRound(4);
	second.a.StartRound(4);
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	PortsSink atFirst;
	first.DeliverToB(atFirst);
	SIM_EXPECT(atFirst.packetCount == 1);
}


// A control packet goes to the ports that are up only: a down port is skipped and counted linkDown on that port (design 4.4).
void TestControlPacketSkipsADownPort() {
	ResetPortsState();
	ReportingPacketLine first{VUB::Faults{}};
	ReportingPacketLine second{VUB::Faults{}};
	ReportingPortsStack stack(first.a, second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());
	stack.Process();

	second.SetLinkUp(false);
	testNowUs = 100;
	stack.Process();

	VUB::AddressMeta meta;
	meta.peer = 0;
	meta.flags = VUB::Meta::ControlFlag;
	const std::array<uint8, 1> payload{0xE5};
	first.a.StartRound(4);
	second.a.StartRound(4);
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	PortsSink atFirst;
	PortsSink atSecond;
	first.DeliverToB(atFirst);
	second.DeliverToB(atSecond);
	SIM_EXPECT(atFirst.packetCount == 1);
	SIM_EXPECT(atSecond.packetCount == 0);
	SIM_EXPECT(stack.Drops().linkDown == 1);
	SIM_EXPECT(stack.Drops().forward.forwardLinkDown == 0);
}


// An application packet with every port down waits on port 0 under Wait, and is refused with noConnection under Fail (design 4.4).
void TestApplicationSendWithEveryPortDown() {
	ResetPortsState();
	ReportingPacketLine first{VUB::Faults{}};
	ReportingPacketLine second{VUB::Faults{}};
	WaitingReportingPortsStack stack(first.a, second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());
	stack.Process();

	first.SetLinkUp(false);
	second.SetLinkUp(false);
	testNowUs = 100;
	stack.Process();

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0xE5};
	first.a.StartRound(4);
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	PortsSink atFirst;
	first.DeliverToB(atFirst);
	SIM_EXPECT(atFirst.packetCount == 0);

	// Port 0 comes back: the copy that waited on it goes out.
	first.SetLinkUp(true);
	testNowUs = 200;
	first.a.StartRound(4);
	stack.Process();
	first.DeliverToB(atFirst);
	SIM_EXPECT(atFirst.packetCount == 1);

	// The same with Fail: no port up is noConnection, and nothing is queued.
	ResetPortsState();
	ReportingPacketLine third{VUB::Faults{}};
	ReportingPacketLine fourth{VUB::Faults{}};
	ReportingPortsStack failing(third.a, fourth.a);
	SIM_EXPECT(failing.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(failing.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());
	failing.Process();
	third.SetLinkUp(false);
	fourth.SetLinkUp(false);
	testNowUs = 300;
	failing.Process();
	third.a.StartRound(4);
	SIM_EXPECT(failing.Send(payload, meta) == ResultStatus::noConnection);
	failing.Process();
	PortsSink atThird;
	third.DeliverToB(atThird);
	SIM_EXPECT(atThird.packetCount == 0);
}


// A forwarded copy for a down port under Fail is not queued and counts forwardLinkDown (design 4.3 step 3, item D).
void TestForwardToDownPortCountsLinkDown() {
	ResetPortsState();
	ReportingPacketLine first{VUB::Faults{}};
	ReportingPacketLine second{VUB::Faults{}};
	ReportingPortsStack stack(first.a, second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	stack.Process();

	// 0x05 is heard on port 1; then port 1 goes down and its route is cleared.
	testNowUs = 1000;
	const std::array<uint8, 5> fromFive{0x00, 0x04, 0x01, 0x05, 0xA1};
	SIM_EXPECT(second.b.Send(fromFive) == ResultStatus::ok);
	PortsFeed secondFeed{stack, 1};
	second.DeliverToA(secondFeed);
	stack.Process();
	second.SetLinkUp(false);
	testNowUs = 2000;
	stack.Process();
	PortsSink atSecond;
	second.DeliverToB(atSecond);

	// A packet from port 0 for 0x05 has no route now, so it is forwarded to port 1 only, the port it did not arrive on, and that port is
	// down under Fail: the copy is counted and not queued.
	testNowUs = 3000;
	const std::array<uint8, 5> toFive{0x00, 0x04, 0x05, 0x02, 0xB2};
	SIM_EXPECT(first.b.Send(toFive) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	first.DeliverToA(firstFeed);
	stack.Process();
	second.DeliverToB(atSecond);
	SIM_EXPECT(atSecond.packetCount == 0);
	SIM_EXPECT(stack.Drops().forward.forwardLinkDown == 1);
	SIM_EXPECT(stack.Drops().forward.forwardTooLong == 0);
	SIM_EXPECT(stack.Drops().forward.forwardQueueFull == 0);
}


// A forwarded copy whose target queue is full counts forwardQueueFull and is not queued (design 4.6). The queue holds one packet.
void TestForwardToFullQueueCountsQueueFull() {
	ResetPortsState();
	PortLinkPair ports;
	PortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	// Two unknown-destination packets from port 0 in one Process: the first copy fills port 1's queue, the second finds it full.
	testNowUs = 1000;
	const std::array<uint8, 5> unknown{0x00, 0x04, 0x07, 0x02, 0xC3};
	SIM_EXPECT(ports.first.b.Send(unknown) == ResultStatus::ok);
	SIM_EXPECT(ports.first.b.Send(unknown) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	ports.first.DeliverToA(firstFeed);
	stack.Process();
	SIM_EXPECT(stack.Drops().forward.forwardQueueFull == 1);
	SIM_EXPECT(stack.Drops().forward.forwardTooLong == 0);
	SIM_EXPECT(stack.Drops().forward.forwardLinkDown == 0);
}


// A packet link that records the order in which the ports of one stack sent, so the rotation of design 4.5 is visible.
struct OrderedLink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().Framed().MaxPacket(64).FullDuplex();


	ResultStatus Send(std::span<const uint8> packet) {
		(void)packet;
		if (sentCount < sentOrder.size()) {
			sentOrder[sentCount] = id;
		}

		sentCount++;
		return ResultStatus::ok;
	}


	inline static std::array<uint8, 8> sentOrder{};
	inline static std::size_t sentCount = 0;
	uint8 id = 0;
};


// Two ports on ordered links, no route table, no link state: an own packet with no route goes to both ports.
using OrderedPortsStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Address<VUB::Address<1, 4>>()
		.Port<+[] {
			return VUB::Hop().Link<OrderedLink>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<OrderedLink>();
		}>()
		.MaxPayload(16)
		.OnReceive<&PortsReceive>();
}>;


// The ports take turns: the cursor advances on each Process, and the egress starts at the port it names, so two queued packets leave in
// the turn of design 4.5 rather than always in port order.
void TestThePortsTakeTurnsToSend() {
	ResetPortsState();
	OrderedLink first;
	first.id = 0;
	OrderedLink second;
	second.id = 1;
	OrderedLink::sentCount = 0;
	OrderedPortsStack stack(first, second);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0xE5};
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	SIM_EXPECT(OrderedLink::sentCount == 2);
	SIM_EXPECT(OrderedLink::sentOrder[0] == 1);
	SIM_EXPECT(OrderedLink::sentOrder[1] == 0);

	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	SIM_EXPECT(OrderedLink::sentCount == 4);
	SIM_EXPECT(OrderedLink::sentOrder[2] == 0);
	SIM_EXPECT(OrderedLink::sentOrder[3] == 1);
}


// The address block's optional PortDown hook is told of a link down of each port, ahead of the routes of that port being cleared.
void TestPortDownHookOfTheBlock() {
	ResetPortsState();
	ReportingPacketLine first{VUB::Faults{}};
	ReportingPacketLine second{VUB::Faults{}};
	HookedPortsStack stack(first.a, second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	stack.Process();
	SIM_EXPECT(stack.Find<PortDownBlock>().downCount == 0);

	second.SetLinkUp(false);
	testNowUs = 100;
	stack.Process();
	SIM_EXPECT(stack.Find<PortDownBlock>().downCount == 1);
	SIM_EXPECT(stack.Find<PortDownBlock>().lastPort == 1);

	first.SetLinkUp(false);
	testNowUs = 200;
	stack.Process();
	SIM_EXPECT(stack.Find<PortDownBlock>().downCount == 2);
	SIM_EXPECT(stack.Find<PortDownBlock>().lastPort == 0);
}


// A layer above the address is told of a port's change with that port's index, so a multi-port chain names the port that changed
// (design 4.7); a one-link chain keeps OnLink(up, now) and its rows.
void TestOnLinkCarriesThePortIndex() {
	ResetPortsState();
	ReportingPacketLine first{VUB::Faults{}};
	ReportingPacketLine second{VUB::Faults{}};
	WatchedPortsStack stack(first.a, second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	stack.Process();
	SIM_EXPECT(stack.Find<PortWatch>().downs == 0);

	second.SetLinkUp(false);
	testNowUs = 100;
	stack.Process();
	SIM_EXPECT(stack.Find<PortWatch>().downs == 1);
	SIM_EXPECT(stack.Find<PortWatch>().lastPort == 1);
	SIM_EXPECT(stack.Find<PortWatch>().lastUp == false);

	first.SetLinkUp(false);
	testNowUs = 200;
	stack.Process();
	SIM_EXPECT(stack.Find<PortWatch>().downs == 2);
	SIM_EXPECT(stack.Find<PortWatch>().lastPort == 0);
}


// An unknown unicast from port 0 (0x07 is in no table and no route) goes to every port except the arrival port, so port 1 gets it and
// port 0 does not (row 8, 4.3 step 2). The count is lowered by one on the copy.
void TestUnknownUnicastSkipsTheArrivalPort() {
	ResetPortsState();
	PortLinkPair ports;
	PortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	testNowUs = 1000;
	const std::array<uint8, 5> unknown{0x00, 0x04, 0x07, 0x02, 0xC3};
	SIM_EXPECT(ports.first.b.Send(unknown) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	ports.first.DeliverToA(firstFeed);
	PortsSink atFirst;
	PortsSink atSecond;
	stack.Process();
	ports.first.DeliverToB(atFirst);
	ports.second.DeliverToB(atSecond);
	const std::array<uint8, 5> copied{0x00, 0x03, 0x07, 0x02, 0xC3};
	SIM_EXPECT(atFirst.packetCount == 0);
	SIM_EXPECT(IsOnePacket(atSecond, copied));
	SIM_EXPECT(portsDelivered == 0);
}


// A broadcast from port 0 (dst all ones, row 6) is delivered here, reach everyone, and copied to every port but the arrival port.
void TestBroadcastIsDeliveredAndCopiedToEveryOtherPort() {
	ResetPortsState();
	PortLinkPair ports;
	PortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	testNowUs = 1000;
	const std::array<uint8, 5> everyone{0x00, 0x04, 0xFF, 0x02, 0xD4};
	SIM_EXPECT(ports.first.b.Send(everyone) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	ports.first.DeliverToA(firstFeed);
	PortsSink atFirst;
	PortsSink atSecond;
	stack.Process();
	ports.first.DeliverToB(atFirst);
	ports.second.DeliverToB(atSecond);
	const std::array<uint8, 5> copied{0x00, 0x03, 0xFF, 0x02, 0xD4};
	SIM_EXPECT(portsDelivered == 1);
	SIM_EXPECT(portsLastReach == VUB::Reach::everyone);
	SIM_EXPECT(portsLastPayload == 0xD4);
	SIM_EXPECT(atFirst.packetCount == 0);
	SIM_EXPECT(IsOnePacket(atSecond, copied));
}


// A mask packet whose value matches this node (value 0x00, mask 0xF0 at node 0x01) is matched by the mask rule only: it is delivered
// once with the mask reach and forwarded to every port but the arrival one, its count lowered by one (row 7, decision 6).
void TestMaskIsDeliveredAndForwarded() {
	ResetPortsState();
	PortLinkPair ports;
	PortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	testNowUs = 1000;
	const std::array<uint8, 6> mask{0x01, 0x04, 0x00, 0x02, 0xF0, 0x55};
	SIM_EXPECT(ports.first.b.Send(mask) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	ports.first.DeliverToA(firstFeed);
	PortsSink atFirst;
	PortsSink atSecond;
	stack.Process();
	ports.first.DeliverToB(atFirst);
	ports.second.DeliverToB(atSecond);

	SIM_EXPECT(portsDelivered == 1);
	SIM_EXPECT(portsLastReach == VUB::Reach::mask);
	SIM_EXPECT(portsLastPayload == 0x55);
	const std::array<uint8, 6> forwarded{0x01, 0x03, 0x00, 0x02, 0xF0, 0x55};
	SIM_EXPECT(atFirst.packetCount == 0);
	SIM_EXPECT(IsOnePacket(atSecond, forwarded));
}


// A mask that does not match this node is forwarded to every port but the arrival one, and nothing is delivered: node 0x01 against
// value 0x40 under mask 0xF0 matches nothing here (row 8).
void TestMaskThatDoesNotMatchIsForwardedOnly() {
	ResetPortsState();
	PortLinkPair ports;
	PortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	testNowUs = 1000;
	const std::array<uint8, 6> mask{0x01, 0x04, 0x40, 0x02, 0xF0, 0x66};
	SIM_EXPECT(ports.first.b.Send(mask) == ResultStatus::ok);
	PortsFeed firstFeed{stack, 0};
	ports.first.DeliverToA(firstFeed);
	PortsSink atFirst;
	PortsSink atSecond;
	stack.Process();
	ports.first.DeliverToB(atFirst);
	ports.second.DeliverToB(atSecond);

	SIM_EXPECT(portsDelivered == 0);
	const std::array<uint8, 6> forwarded{0x01, 0x03, 0x40, 0x02, 0xF0, 0x66};
	SIM_EXPECT(atFirst.packetCount == 0);
	SIM_EXPECT(IsOnePacket(atSecond, forwarded));
}


// An own packet to a learned peer leaves on the route's port only: the header is the destination, then this node, with the count of an
// own packet (TtlStart 4), and nothing goes out on port 0 (4.4, the route port up).
void TestOwnPacketToALearnedPeerLeavesOnItsPort() {
	ResetPortsState();
	PortLinkPair ports;
	PortsStack stack(ports.first.a, ports.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	testNowUs = 1000;
	const std::array<uint8, 5> fromFive{0x00, 0x04, 0x01, 0x05, 0xA1};
	SIM_EXPECT(ports.second.b.Send(fromFive) == ResultStatus::ok);
	PortsFeed secondFeed{stack, 1};
	ports.second.DeliverToA(secondFeed);
	stack.Process();

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0xE5};
	ports.first.a.StartRound(4);
	ports.second.a.StartRound(4);
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	PortsSink atFirst;
	PortsSink atSecond;
	ports.first.DeliverToB(atFirst);
	ports.second.DeliverToB(atSecond);
	const std::array<uint8, 5> own{0x00, 0x04, 0x05, 0x01, 0xE5};
	SIM_EXPECT(atFirst.packetCount == 0);
	SIM_EXPECT(IsOnePacket(atSecond, own));
}


int main() {
	TestRoutedPacketArrivesOnTheLearnedPortOnly();
	TestForwardClampsCountToTheNodesStart();
	TestFreshRouteStaysUntilIdle();
	TestPerPortLinkState();
	TestPortDownClearsItsRoutes();
	TestPortDownHookOfTheBlock();
	TestOnLinkCarriesThePortIndex();
	TestControlPacketSkipsADownPort();
	TestApplicationSendWithEveryPortDown();
	TestForwardToDownPortCountsLinkDown();
	TestForwardToFullQueueCountsQueueFull();
	TestThePortsTakeTurnsToSend();
	TestUnknownUnicastSkipsTheArrivalPort();
	TestBroadcastIsDeliveredAndCopiedToEveryOtherPort();
	TestMaskIsDeliveredAndForwarded();
	TestMaskThatDoesNotMatchIsForwardedOnly();
	TestOwnPacketToALearnedPeerLeavesOnItsPort();
	return SimFinish("TestVubStackPorts");
}
