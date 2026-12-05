#include "SimCheck.h"
#include "ReliableChains.h"
#include <Protocols/VUB/TestKit/Loopback.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


// The sessionless option: no sync, no boot value, no tags. Send works from construction, the numbers start where SetStart puts them,
// and the receiver takes its base from the first packet. The restart rule is the one of the wiki page (Layer/VUB::Reliable).


// Packet chain of the sessionless layer, no transform, over a packet line that does not report.
using SessionlessWire = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<ReliableLayer>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(40).OnOutcome<&ReliableOutcome>().OnRestart<&ReliableRestart>()
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&ReliableReceive>()
		.Clock<&TestClock>();
}>;


// The same with 8-bit sequence numbers.
using SessionlessWire8 = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<ReliableLayer>().Sessionless().Retries(3).TimeoutMs(200).Window(4).SequenceBits(8).PayloadBytes(40).OnOutcome<&ReliableOutcome>().OnRestart<&ReliableRestart>()
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&ReliableReceive>()
		.Clock<&TestClock>();
}>;


// The sessionless chain with the XOR check, over a packet line with drops, corruption, duplicates and delays that keep the order.
using SessionlessCheck = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<ReliableLayer>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(40).OnOutcome<&ReliableOutcome>().OnRestart<&ReliableRestart>()
		.Transform<XorTransform>()
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&ReliableReceive>()
		.Clock<&TestClock>();
}>;


// The sessionless chain with the in-order option: a packet ahead of a gap is held until the gap fills.
using SessionlessInOrder = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<VUB::ReliableOf<40, 4, true>>().Sessionless().Retries(3).TimeoutMs(200).PayloadBytes(40).OnOutcome<&ReliableOutcome>()
		.OnRestart<&ReliableRestart>()
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&ReliableReceive>()
		.Clock<&TestClock>();
}>;


// A sequenced packet of the layer with 16-bit numbers: the flags 0x01, the number (little-endian), the window base delta, and the payload
// of id (two bytes, little-endian).
inline std::array<uint8, 6> SessionlessData(uint16 sequence, uint8 delta, uint16 id) {
	return {0x01, static_cast<uint8>(sequence & 0xFF), static_cast<uint8>(sequence >> 8), delta, static_cast<uint8>(id & 0xFF),
		static_cast<uint8>(id >> 8)};
}


// The same with 8-bit numbers.
inline std::array<uint8, 5> SessionlessData8(uint8 sequence, uint8 delta, uint16 id) {
	return {0x01, sequence, delta, static_cast<uint8>(id & 0xFF), static_cast<uint8>(id >> 8)};
}


// Feeds one packet to a stack as its link would, and runs the stack, so the packet is taken.
template<typename Stack, std::size_t Size>
void Inject(Stack& stack, const std::array<uint8, Size>& packet) {
	stack.FeedPacket(std::span<const uint8>(packet.data(), packet.size()));
	stack.Process();
}


// One round of a packet line: the near stack sends, the far stack takes the packets and answers, and the answers come back.
template<typename Line, typename Stack>
void SessionlessRound(Line& line, Stack& near, Stack& far) {
	near.Process();
	line.DeliverToB(far);
	far.Process();
	line.DeliverToA(near);
	near.Process();
}


// Runs total packets of the faulty traffic: one send attempt and one step of both stacks each step. Stops when every outcome is in.
template<typename Line, typename Stack>
void RunSessionlessTraffic(Line& line, Stack& near, Stack& far, std::size_t total, uint32 stepUs, uint32 limitUs) {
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


// Every id below total has one outcome, and is passed up at most once; an ok outcome means it was passed up, and a failed one means
// it was reported retryExhausted. Returns the number of ok outcomes in failed.
std::size_t CheckSessionlessOnce(std::size_t total, std::size_t& failed) {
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


// Send works from construction: the first Send is ok, with no session value, no Process and no sync, and the packets are delivered.
void TestSendWorksFromConstruction() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire near(line.a);
	SessionlessWire far(line.b);
	SIM_EXPECT(ReliableSend(near, 1) == ResultStatus::ok);
	SIM_EXPECT(ReliableSend(near, 2) == ResultStatus::ok);
	for (std::size_t round = 0; round < 3; round++) {
		SessionlessRound(line, near, far);
	}

	SIM_EXPECT(testDelivered[1] == 1);
	SIM_EXPECT(testDelivered[2] == 1);
	SIM_EXPECT(testStatus[1] == ResultStatus::ok);
	SIM_EXPECT(testStatus[2] == ResultStatus::ok);
	SIM_EXPECT(testRestarts == 0);
}


// SetStart sets the first number on the wire: 0x1234 is the number of the first packet, and the window base delta is 0.
void TestSetStartSetsTheFirstNumberOnTheWire() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire near(line.a);
	SIM_EXPECT(near.Find<ReliableLayer>().SetStart(0x1234) == ResultStatus::ok);
	SIM_EXPECT(ReliableSend(near, 1) == ResultStatus::ok);
	near.Process();
	ReliableCapture capture;
	line.DeliverToB(capture);
	SIM_EXPECT(capture.count == 1);
	std::array<uint8, 12> packet = {0x01, 0x34, 0x12, 0x00, 0x01, 0x00, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
	SIM_EXPECT(CaptureIs(capture, 0, packet));
}


// Without SetStart the first number is 0, and the next packet has the window base delta 1 while the first is unacknowledged.
void TestSecondPacketHasTheBaseDeltaOfTheFirst() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire near(line.a);
	SIM_EXPECT(ReliableSend(near, 1) == ResultStatus::ok);
	SIM_EXPECT(ReliableSend(near, 2) == ResultStatus::ok);
	near.Process();
	ReliableCapture capture;
	line.DeliverToB(capture);
	SIM_EXPECT(capture.count == 2);
	std::array<uint8, 12> first = {0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
	std::array<uint8, 12> second = {0x01, 0x01, 0x00, 0x01, 0x02, 0x00, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
	SIM_EXPECT(CaptureIs(capture, 0, first));
	SIM_EXPECT(CaptureIs(capture, 1, second));
}


// SetStart after the first Send is refused with busy, and the numbers go on from the first one.
void TestSetStartAfterTheFirstSendIsRefused() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire near(line.a);
	SIM_EXPECT(ReliableSend(near, 1) == ResultStatus::ok);
	SIM_EXPECT(near.Find<ReliableLayer>().SetStart(0x0100) == ResultStatus::busy);
	SIM_EXPECT(ReliableSend(near, 2) == ResultStatus::ok);
	near.Process();
	ReliableCapture capture;
	line.DeliverToB(capture);
	SIM_EXPECT(capture.count == 2);
	std::array<uint8, 12> second = {0x01, 0x01, 0x00, 0x01, 0x02, 0x00, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
	SIM_EXPECT(CaptureIs(capture, 1, second));
}


// The first data packet sets the receive base from the window base it carries: number 0x1235 with delta 1 gives base 0x1234, and the
// packet is new.
void TestFirstPacketSetsTheReceiveBase() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire far(line.b);
	Inject(far, SessionlessData(0x1235, 1, 7));
	SIM_EXPECT(testDelivered[7] == 1);
	Inject(far, SessionlessData(0x1236, 1, 8));
	SIM_EXPECT(testDelivered[8] == 1);
	SIM_EXPECT(testRestarts == 0);
}


// A receiver that restarted has no base. A packet passed up before the restart, and sent again, is passed up again.
void TestRestartedReceiverPassesUpAResendAgain() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	{
		SessionlessWire before(line.b);
		Inject(before, SessionlessData(10, 0, 5));
		SIM_EXPECT(testDelivered[5] == 1);
	}

	{
		SessionlessWire after(line.b);
		Inject(after, SessionlessData(10, 0, 5));
	}

	SIM_EXPECT(testDelivered[5] == 2);
}


// A sender that restarts far from the receive base is taken at once: the base is 1001, and the new run starts at 0, which is more than
// one window behind it. The restart is reported once.
void TestSenderRestartFarFromTheBaseIsTakenAtOnce() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire far(line.b);
	Inject(far, SessionlessData(1000, 0, 100));
	SIM_EXPECT(testDelivered[100] == 1);
	Inject(far, SessionlessData(0, 0, 200));
	SIM_EXPECT(testDelivered[200] == 1);
	SIM_EXPECT(testRestarts == 1);
	Inject(far, SessionlessData(1, 1, 201));
	SIM_EXPECT(testDelivered[201] == 1);
	SIM_EXPECT(testRestarts == 1);
}


// At the bound: the receive base is 101, and the sender's oldest number is 97, four below it. That is the largest distance one run
// produces (the window), so the packets are the same run: 97 to 100 are resends, acknowledged and not passed up, and 101 is new. The
// loss is the window: four packets. The restart is not reported.
void TestSenderRestartAtTheWindowIsTheSameRun() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire far(line.b);
	Inject(far, SessionlessData(100, 0, 100));
	SIM_EXPECT(testDelivered[100] == 1);
	Inject(far, SessionlessData(97, 0, 97));
	Inject(far, SessionlessData(98, 1, 98));
	Inject(far, SessionlessData(99, 2, 99));
	Inject(far, SessionlessData(100, 3, 300));
	SIM_EXPECT(testDelivered[97] == 0);
	SIM_EXPECT(testDelivered[98] == 0);
	SIM_EXPECT(testDelivered[99] == 0);
	SIM_EXPECT(testDelivered[300] == 0);
	SIM_EXPECT(testRestarts == 0);
	Inject(far, SessionlessData(101, 4, 101));
	SIM_EXPECT(testDelivered[101] == 1);
	SIM_EXPECT(testRestarts == 0);
}


// One past the bound: the sender's oldest number is 96, five below the base 101. That is more than one run produces, so it is a
// restart: 96 is taken at once, and the run after it is passed up in order. The restart is reported once.
void TestSenderRestartOnePastTheWindowIsTaken() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire far(line.b);
	Inject(far, SessionlessData(100, 0, 100));
	SIM_EXPECT(testDelivered[100] == 1);
	Inject(far, SessionlessData(96, 0, 96));
	SIM_EXPECT(testDelivered[96] == 1);
	SIM_EXPECT(testRestarts == 1);
	Inject(far, SessionlessData(97, 1, 97));
	Inject(far, SessionlessData(98, 2, 98));
	Inject(far, SessionlessData(99, 3, 99));
	Inject(far, SessionlessData(100, 4, 300));
	SIM_EXPECT(testDelivered[97] == 1);
	SIM_EXPECT(testDelivered[98] == 1);
	SIM_EXPECT(testDelivered[99] == 1);
	SIM_EXPECT(testDelivered[300] == 1);
	SIM_EXPECT(testRestarts == 1);
}


// The same bound with 8-bit numbers, across the wrap: the base is 0x02 after 0xFE to 0x01 went up. A sender base of 0xFE is four
// below it, the same run, and its packets are not passed up. A base of 0xFD is six below, a restart, passed up at once.
void TestEightBitBoundAcrossTheWrap() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire8 far(line.b);
	Inject(far, SessionlessData8(0xFE, 0, 1));
	Inject(far, SessionlessData8(0xFF, 0, 2));
	Inject(far, SessionlessData8(0x00, 0, 3));
	Inject(far, SessionlessData8(0x01, 0, 4));
	SIM_EXPECT(testDelivered[1] == 1);
	SIM_EXPECT(testDelivered[4] == 1);
	Inject(far, SessionlessData8(0xFE, 0, 10));
	Inject(far, SessionlessData8(0xFF, 1, 11));
	Inject(far, SessionlessData8(0x00, 2, 12));
	Inject(far, SessionlessData8(0x01, 3, 13));
	SIM_EXPECT(testDelivered[10] == 0);
	SIM_EXPECT(testDelivered[11] == 0);
	SIM_EXPECT(testDelivered[12] == 0);
	SIM_EXPECT(testDelivered[13] == 0);
	SIM_EXPECT(testRestarts == 0);
	Inject(far, SessionlessData8(0x02, 4, 14));
	SIM_EXPECT(testDelivered[14] == 1);
	Inject(far, SessionlessData8(0xFD, 0, 20));
	SIM_EXPECT(testDelivered[20] == 1);
	SIM_EXPECT(testRestarts == 1);
}


// An acknowledgement is a flag byte 0x12 and the number: the receiver acknowledges the packet 0x0010 with 0x12, 0x10, 0x00.
void TestAcknowledgementBytes() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire far(line.b);
	Inject(far, SessionlessData(0x0010, 0, 1));
	ReliableCapture capture;
	line.DeliverToA(capture);
	SIM_EXPECT(capture.count == 1);
	std::array<uint8, 3> ack = {0x12, 0x10, 0x00};
	SIM_EXPECT(CaptureIs(capture, 0, ack));
}


// A resync request has no meaning without sessions: the packet is refused, nothing is passed up, and nothing is sent.
void TestResyncRequestIsRefused() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessWire far(line.b);
	std::array<uint8, 2> resync = {0x08, 0x00};
	Inject(far, resync);
	ReliableCapture capture;
	line.DeliverToA(capture);
	SIM_EXPECT(capture.count == 0);
	SIM_EXPECT(testRestarts == 0);
}


// Delivery over a link with drops, corrupted packets, duplicates and delays that keep the order, for 1000 seeds. Every packet is
// passed up once or reported retryExhausted, and nothing is reported as a restart: the order is kept, so no run is restarted.
void TestDeliveryOverFaultyLinkForManySeeds() {
	const std::size_t total = 20;
	std::size_t drops = 0;
	std::size_t duplicates = 0;
	for (uint32 seed = 1; seed <= 1000; seed++) {
		ResetReliableState();
		VUB::Faults faults;
		faults.seed = seed;
		faults.dropPercent = 10;
		faults.corruptPercent = 5;
		faults.duplicatePercent = 5;
		faults.maxDelayUs = 200;
		faults.keepsOrder = true;
		PacketLine line(faults);
		SessionlessCheck near(line.a);
		SessionlessCheck far(line.b);
		near.Process();
		far.Process();
		RunSessionlessTraffic(line, near, far, total, 100, 60000000);
		std::size_t failed = 0;
		std::size_t okCount = CheckSessionlessOnce(total, failed);
		SIM_EXPECT(okCount + failed == total);
		SIM_EXPECT(testRestarts == 0);
		drops += static_cast<std::size_t>(line.toB.Counts().dropped + line.toA.Counts().dropped);
		duplicates += static_cast<std::size_t>(line.toB.Counts().duplicated + line.toA.Counts().duplicated);
	}

	// The faults were applied: the seeds drop and duplicate packets, so the runs are not on a clean link.
	SIM_EXPECT(drops > 0);
	SIM_EXPECT(duplicates > 0);
}


// Without sessions and with the in-order option, a packet ahead of a gap is held: it is not passed up until the gap fills, and then the
// held packets go up in order with the packet that filled the gap.
void TestSessionlessInOrderHoldsUntilTheGapFills() {
	ResetReliableState();
	PacketLine line(VUB::Faults{});
	SessionlessInOrder far(line.b);
	Inject(far, SessionlessData(0x0010, 0, 1));
	SIM_EXPECT(testDelivered[1] == 1);
	Inject(far, SessionlessData(0x0012, 1, 3));
	SIM_EXPECT(testDelivered[3] == 0);
	Inject(far, SessionlessData(0x0011, 0, 2));
	SIM_EXPECT(testDelivered[2] == 1);
	SIM_EXPECT(testDelivered[3] == 1);
	SIM_EXPECT(testRestarts == 0);
}


// The in-order chain over a link that keeps the order, with drops and duplicates, for 200 seeds: each packet is passed up once or
// reported retryExhausted. Corruption is left out, since the chain has no check to refuse it.
void TestSessionlessInOrderDeliveryForManySeeds() {
	const std::size_t total = 20;
	for (uint32 seed = 1; seed <= 200; seed++) {
		ResetReliableState();
		VUB::Faults faults;
		faults.seed = seed;
		faults.dropPercent = 10;
		faults.duplicatePercent = 5;
		faults.maxDelayUs = 200;
		faults.keepsOrder = true;
		PacketLine line(faults);
		SessionlessInOrder near(line.a);
		SessionlessInOrder far(line.b);
		near.Process();
		far.Process();
		RunSessionlessTraffic(line, near, far, total, 100, 60000000);
		std::size_t failed = 0;
		std::size_t okCount = CheckSessionlessOnce(total, failed);
		SIM_EXPECT(okCount + failed == total);
	}
}


int main() {
	TestSessionlessInOrderHoldsUntilTheGapFills();
	TestSessionlessInOrderDeliveryForManySeeds();
	TestSendWorksFromConstruction();
	TestSetStartSetsTheFirstNumberOnTheWire();
	TestSecondPacketHasTheBaseDeltaOfTheFirst();
	TestSetStartAfterTheFirstSendIsRefused();
	TestFirstPacketSetsTheReceiveBase();
	TestRestartedReceiverPassesUpAResendAgain();
	TestSenderRestartFarFromTheBaseIsTakenAtOnce();
	TestSenderRestartAtTheWindowIsTheSameRun();
	TestSenderRestartOnePastTheWindowIsTaken();
	TestEightBitBoundAcrossTheWrap();
	TestAcknowledgementBytes();
	TestResyncRequestIsRefused();
	TestDeliveryOverFaultyLinkForManySeeds();
	return SimFinish("TestVubReliableSessionless");
}
