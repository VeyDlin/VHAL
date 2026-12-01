#include "SimCheck.h"
#include "Chains.h"
#include "ReliableChains.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Builder.h>
#include <Drivers/Interface/VUB/Layer/Reliable.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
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


// The stack of the same block with the outcome and restart hooks, over the reporting line, so a test sees what the stack settles.
using AddressedReliableStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<AddressedReliable>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(40).OnOutcome<&ReliableOutcome>().OnRestart<&ReliableRestart>()
		.Address<VUB::Address<1, 2>>()
		.Link<ReportingPacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&AddressedReceive>()
		.Clock<&TestClock>();
}>;


// The far end of the line counts the packets it is given: a packet the stack sends to a freed index would show here.
struct AddrReliableSink {
	std::size_t packetCount = 0;


	void Feed(uint8) {
	}


	void FeedPacket(std::span<const uint8>) {
		packetCount++;
	}
};


// The stack's Forget of peer 1 frees its index. The layer settles that peer's open packet with noConnection in the stack's Process, and
// after the Forget no packet is sent to the index: not the retries of the open packet, and not a new one.
void TestForgetSettlesTheFreedPeersPacketAndSendsNothingMore() {
	ResetReliableState();
	ReportingPacketLine line(VUB::Faults{});
	AddressedReliableStack stack(line.a);
	stack.template Find<AddressedReliable>().SetSession(ReliableSession);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());
	Result<VUB::PeerRef<1>> far = stack.Peers().Add(VUB::Node<1>{{0x02}});
	SIM_EXPECT(far.IsOk());
	SIM_EXPECT(far.Value().index == 1);

	AddressedReliableStack receiver(line.b);
	receiver.template Find<AddressedReliable>().SetSession(ReliableSession);
	SIM_EXPECT(receiver.SetAddress(VUB::Node<1>{{0x02}}) == ResultStatus::ok);
	SIM_EXPECT(receiver.Peers().Add(VUB::Node<1>{{0x01}}).IsOk());

	// The handshake: both ends take a round, so the link is up for each record. The far end is then left silent: it never acknowledges
	// the packet of the test, so that packet is open when the peer is freed.
	testNowUs = 0;
	line.SetNow(0);
	stack.Process();
	receiver.Process();
	line.DeliverToB(receiver);
	receiver.Process();
	line.DeliverToA(stack);
	stack.Process();

	VUB::AddressMeta meta;
	meta.peer = far.Value().index;
	std::array<uint8, 8> bytes = ReliablePayload(7);

	// The first Send starts the session of the peer's record: it is busy, and the sync goes out at the next Process. The receiver
	// acknowledges the sync in the second round, and then the Send is accepted.
	SIM_EXPECT(stack.Send(std::span<const uint8>(bytes.data(), bytes.size()), meta) == ResultStatus::busy);
	stack.Process();
	line.DeliverToB(receiver);
	receiver.Process();
	line.DeliverToA(stack);
	stack.Process();
	SIM_EXPECT(stack.Send(std::span<const uint8>(bytes.data(), bytes.size()), meta) == ResultStatus::ok);
	stack.Process();

	AddrReliableSink sink;
	line.DeliverToB(sink);
	SIM_EXPECT(sink.packetCount > 0);
	SIM_EXPECT(testOutcomes[7] == 0);

	testNowUs = 1000;
	line.SetNow(1000);
	std::size_t sentAtForget = sink.packetCount;
	SIM_EXPECT(stack.Peers().Forget(far.Value()) == ResultStatus::ok);
	stack.Process();
	SIM_EXPECT(testOutcomes[7] == 1);
	SIM_EXPECT(testStatus[7] == ResultStatus::noConnection);

	// A send to the freed index is not accepted: the index names no peer until a new one is added.
	SIM_EXPECT(stack.Send(std::span<const uint8>(bytes.data(), bytes.size()), meta) != ResultStatus::ok);

	for (uint32 now = 2000; now <= 5000000; now += 1000) {
		testNowUs = now;
		line.SetNow(now);
		stack.Process();
	}

	line.DeliverToB(sink);
	SIM_EXPECT(sink.packetCount == sentAtForget);
	SIM_EXPECT(testOutcomes[7] == 1);
}


int main() {
	TestForgetSettlesTheFreedPeersPacketAndSendsNothingMore();
	return SimFinish("TestVubReliableAddressed");
}
