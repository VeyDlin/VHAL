#include "SimCheck.h"
#include "ReliableChains.h"
#include <Drivers/Interface/VUB/TestKit/Loopback.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include <type_traits>


// A chain without an address block: its packets carry no peer, so every delivery reports peer 0 and the reach own. The layer and the
// handler are the delivery layer's own; the test counts what the handler saw in the meta it was given.


inline uint32 testPeerDeliveries = 0;
inline uint32 testPeerNonZero = 0;


void MetaPeerReceive(const VUB::Meta& meta, std::span<const uint8> payload) {
	testPeerDeliveries++;
	if (VUB::PeerOf(meta) != 0) {
		testPeerNonZero++;
	}

	ReliableReceive(meta, payload);
}


// The delivery layer over a packet line, with no address block.
using MetaPeerStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<ReliableLayer>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(40).OnOutcome<&ReliableOutcome>().OnRestart<&ReliableRestart>()
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&MetaPeerReceive>()
		.Clock<&TestClock>();
}>;


// Both ends send one packet each; each packet must be acknowledged, delivered once, and reported with peer 0 and reach own.
void TestReliableRoundTripWithoutAddressKeepsPeerZero() {
	ResetReliableState();
	testPeerDeliveries = 0;
	testPeerNonZero = 0;
	PacketLine line(VUB::Faults{});
	MetaPeerStack near(line.a);
	GiveSession(near);
	MetaPeerStack far(line.b);
	GiveSession(far);
	testNowUs = 0;
	line.SetNow(0);
	near.Process();
	far.Process();
	// The first send of a session starts it and returns busy; the sends go once the sync has been acknowledged.
	SIM_EXPECT(ReliableSend(near, 7) == ResultStatus::busy);
	SIM_EXPECT(ReliableSend(far, 8) == ResultStatus::busy);
	bool nearSent = false;
	bool farSent = false;
	for (uint32 now = 1000; now <= 2000000; now += 1000) {
		testNowUs = now;
		line.SetNow(now);
		near.Process();
		line.DeliverToB(far);
		far.Process();
		line.DeliverToA(near);
		near.Process();
		if (!nearSent) {
			nearSent = ReliableSend(near, 7) == ResultStatus::ok;
		}

		if (!farSent) {
			farSent = ReliableSend(far, 8) == ResultStatus::ok;
		}

		if (nearSent && farSent && testOutcomes[7] == 1 && testOutcomes[8] == 1) {
			break;
		}
	}

	SIM_EXPECT(nearSent);
	SIM_EXPECT(farSent);
	SIM_EXPECT(testOutcomes[7] == 1);
	SIM_EXPECT(testStatus[7] == ResultStatus::ok);
	SIM_EXPECT(testDelivered[7] == 1);
	SIM_EXPECT(testOutcomes[8] == 1);
	SIM_EXPECT(testStatus[8] == ResultStatus::ok);
	SIM_EXPECT(testDelivered[8] == 1);
	SIM_EXPECT(testPeerDeliveries >= 2);
	SIM_EXPECT(testPeerNonZero == 0);
	SIM_EXPECT(testRestarts == 0);
}


// A Meta is the flags alone; the address meta adds the peer and the reach, which start at peer 0 and reach own.
void TestMetaLayoutAndAddressDefaults() {
	SIM_EXPECT(sizeof(VUB::Meta) == 1);
	VUB::AddressMeta addressed;
	SIM_EXPECT(addressed.peer == 0);
	SIM_EXPECT(addressed.reach == VUB::Reach::own);
	SIM_EXPECT(VUB::PeerOf(addressed) == 0);
	addressed.peer = 3;
	SIM_EXPECT(VUB::PeerOf(addressed) == 3);
	VUB::Meta plain;
	SIM_EXPECT(VUB::PeerOf(plain) == 0);
}


// The stack's meta type is the chain's: a chain without an address block carries the flags alone.
void TestChainMetaTypeIsMetaWithoutAddress() {
	SIM_EXPECT((std::is_same_v<MetaPeerStack::MetaType, VUB::Meta>));
}


int main() {
	TestReliableRoundTripWithoutAddressKeepsPeerZero();
	TestMetaLayoutAndAddressDefaults();
	TestChainMetaTypeIsMetaWithoutAddress();
	return SimFinish("TestVubMetaPeer");
}
