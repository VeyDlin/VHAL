#include "SimCheck.h"
#include "ReliableChains.h"
#include <Protocols/VUB/TestKit/Loopback.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


// The window of one: the sender has one packet unsettled at a time. A receiver of such a window owes only its newest acknowledgement, so
// the owed store holds one number and a newer one replaces it. The tests check that, and that the delivery invariant holds on a link
// that keeps the order and on one that reorders.


// The window-one chain without sessions, over a packet line that does not report.
using WindowOneWire = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<ReliableLayer>().Sessionless().Window(1).Retries(3).TimeoutMs(200).PayloadBytes(40).OnOutcome<&ReliableOutcome>()
		.OnRestart<&ReliableRestart>()
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&ReliableReceive>()
		.Clock<&TestClock>();
}>;


// The window-one chain with sessions and the XOR check, for the faulty links.
using WindowOneCheck = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<ReliableLayer>().Window(1).Retries(3).TimeoutMs(200).PayloadBytes(40).OnOutcome<&ReliableOutcome>()
		.OnRestart<&ReliableRestart>()
		.Transform<XorTransform>()
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&ReliableReceive>()
		.Clock<&TestClock>();
}>;


// A sessionless data packet of the layer with 16-bit numbers, as the tests of the sessionless layer write them.
inline std::array<uint8, 6> OneData(uint16 sequence, uint8 delta, uint16 id) {
	return {0x01, static_cast<uint8>(sequence & 0xFF), static_cast<uint8>(sequence >> 8), delta, static_cast<uint8>(id & 0xFF),
		static_cast<uint8>(id >> 8)};
}


// Two packets that arrive in one round, with no Process between them, are both passed up. Their owed acknowledgement is the newest one
// only: the sender of a window of one has no other packet unsettled, so the older acknowledgement is not sent.
void TestWindowOneOwesOnlyTheNewestAcknowledgement() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	WindowOneWire far(line.b);
	std::array<uint8, 6> first = OneData(0x0010, 0, 1);
	std::array<uint8, 6> second = OneData(0x0011, 0, 2);
	far.FeedPacket(std::span<const uint8>(first.data(), first.size()));
	far.FeedPacket(std::span<const uint8>(second.data(), second.size()));
	far.Process();
	SIM_EXPECT(testDelivered[1] == 1);
	SIM_EXPECT(testDelivered[2] == 1);
	ReliableCapture capture;
	line.DeliverToA(capture);
	SIM_EXPECT(capture.count == 1);
	std::array<uint8, 3> newest = {0x12, 0x11, 0x00};
	SIM_EXPECT(CaptureIs(capture, 0, newest));
}


// Settles the packets of a faulty run of total ids and counts the invariant: each id passed up at most once, one outcome each, and an ok
// outcome only for a packet passed up.
std::size_t CheckWindowOneOnce(std::size_t total, std::size_t& failed) {
	std::size_t okCount = 0;
	failed = 0;
	for (std::size_t id = 0; id < total; id++) {
		SIM_EXPECT(testOutcomes[id] == 1);
		SIM_EXPECT(testDelivered[id] <= 1);
		if (testStatus[id] == ResultStatus::ok) {
			SIM_EXPECT(testDelivered[id] == 1);
			okCount++;
		} else {
			SIM_EXPECT(testStatus[id] == ResultStatus::retryExhausted);
			failed++;
		}
	}

	return okCount;
}


// Sends total ids through a window of one over a faulty line, one attempt each step, until every outcome is in.
template<typename Line, typename Stack>
void RunWindowOneTraffic(Line& line, Stack& near, Stack& far, std::size_t total, uint32 stepUs, uint32 limitUs) {
	std::size_t sent = 0;
	uint32 now = 0;
	while (now < limitUs) {
		now += stepUs;
		testNowUs = now;
		line.SetNow(now);
		if (sent < total && ReliableSend(near, static_cast<uint16>(sent)) == ResultStatus::ok) {
			sent++;
		}

		near.Process();
		line.DeliverToB(far);
		far.Process();
		line.DeliverToA(near);
		near.Process();
		std::size_t settled = 0;
		for (std::size_t id = 0; id < sent; id++) {
			if (testOutcomes[id] == 1) {
				settled++;
			}
		}

		if (sent == total && settled == total) {
			break;
		}
	}
}


// The window of one over a link that keeps the order, with drops, corruption and duplicates, for 200 seeds: the invariant holds.
void TestWindowOneDeliveryOnOrderedLinkForManySeeds() {
	const std::size_t total = 20;
	for (uint32 seed = 1; seed <= 200; seed++) {
		ResetReliableState();
		VUB::Faults faults;
		faults.seed = seed;
		faults.dropPercent = 10;
		faults.corruptPercent = 5;
		faults.duplicatePercent = 5;
		faults.maxDelayUs = 200;
		faults.keepsOrder = true;
		PacketLine line(faults);
		WindowOneCheck near(line.a);
		GiveSession(near);
		WindowOneCheck far(line.b);
		GiveSession(far);
		near.Process();
		far.Process();
		RunWindowOneTraffic(line, near, far, total, 100, 60000000);
		std::size_t failed = 0;
		std::size_t okCount = CheckWindowOneOnce(total, failed);
		SIM_EXPECT(okCount + failed == total);
		SIM_EXPECT(testRestarts == 0);
	}
}


// The window of one over a link that reorders: a copy of an older packet can arrive after a newer acknowledgement is owed. The newest
// acknowledgement then replaces it, and the sender times out and sends its packet again, which is acknowledged. The invariant holds for
// 200 seeds, and every packet is passed up once or reported retryExhausted.
void TestWindowOneDeliveryOnReorderingLinkForManySeeds() {
	const std::size_t total = 20;
	for (uint32 seed = 1; seed <= 200; seed++) {
		ResetReliableState();
		VUB::Faults faults;
		faults.seed = seed;
		faults.dropPercent = 10;
		faults.corruptPercent = 5;
		faults.duplicatePercent = 10;
		faults.maxDelayUs = 500;
		PacketLine line(faults);
		WindowOneCheck near(line.a);
		GiveSession(near);
		WindowOneCheck far(line.b);
		GiveSession(far);
		near.Process();
		far.Process();
		RunWindowOneTraffic(line, near, far, total, 100, 60000000);
		std::size_t failed = 0;
		std::size_t okCount = CheckWindowOneOnce(total, failed);
		SIM_EXPECT(okCount + failed == total);
	}
}


int main() {
	TestWindowOneOwesOnlyTheNewestAcknowledgement();
	TestWindowOneDeliveryOnOrderedLinkForManySeeds();
	TestWindowOneDeliveryOnReorderingLinkForManySeeds();
	return SimFinish("TestVubReliableWindowOne");
}
