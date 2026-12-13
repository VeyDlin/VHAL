#include "SimCheck.h"
#include "LinkKit.h"
#include "UsbDoubles.h"
#include <Protocols/Vub/Blocks.h>
#include <Protocols/Vub/Builder.h>
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Link/CdcLink.h>
#include <Protocols/Vub/LinkState.h>
#include <Protocols/Vub/LinkTraits.h>
#include <Protocols/Vub/Receiver.h>
#include <Protocols/Vub/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The CDC link over a CDC-ACM function (FakeCdc, with the same members). Two functions share two queues, one for each direction.


using Wire = ByteQueue<32>;
using CdcDouble = FakeCdc<32>;
using CdcLinkType = Vub::CdcLink<CdcDouble>;


static_assert(Vub::StreamLink<CdcLinkType>);
static_assert(Vub::PollingLink<CdcLinkType>);
static_assert(Vub::ReportingLink<CdcLinkType>);
static_assert(!Vub::ReceivingLink<CdcLinkType>);
static_assert(!Vub::PacketLink<CdcLinkType>);
static_assert(CdcLinkType::traits.reliable);
static_assert(CdcLinkType::traits.reportsState);
static_assert(!CdcLinkType::traits.framed);
static_assert(CdcLinkType::traits.duplex == Vub::Duplex::Full);
static_assert(CdcLinkType::traits.maxPacket == 64);


// What a state sink was told, as the stack's record of the link.
struct StateRecord {
	bool up = false;
	uint32 reports = 0;
	// The first reports in the order they came: history[0] is the first report.
	bool history[8] = { false };
};


void RecordState(void* owner, bool up) {
	StateRecord* record = static_cast<StateRecord*>(owner);
	record->up = up;
	if (record->reports < 8) {
		record->history[record->reports] = up;
	}
	record->reports++;
}


// Write returns how many bytes the function queued: fewer when the ring fills, and 0 when the function is not configured.
void TestWriteReturnsWhatTheRingTakes() {
	Wire ab;
	Wire ba;
	CdcDouble function(ab, ba);
	CdcLinkType link(function);
	std::array<uint8, 40> data{};

	SIM_EXPECT(link.Write(data).Value() == 0);
	function.SetConfigured(true);
	SIM_EXPECT(link.Write(data).Value() == 32);
	SIM_EXPECT(link.Write(data).Value() == 0);
	SIM_EXPECT(ab.Count() == 32);
}


// The state is up while the function is configured and DTR is set. It is sampled in Poll, and the sink is told only of a change.
void TestStateIsUpWhileConfiguredAndTerminalOpen() {
	Wire ab;
	Wire ba;
	CdcDouble function(ab, ba);
	CdcLinkType link(function);
	StateRecord record;
	link.SetStateSink(Vub::StateSink(&record, &RecordState));
	SIM_EXPECT(record.reports == 1);
	SIM_EXPECT(!record.up);

	FeedRecord feed;
	Vub::Receiver receiver = RecordReceiver(feed);
	function.SetConfigured(true);
	link.Poll(receiver);
	SIM_EXPECT(!record.up);
	SIM_EXPECT(record.reports == 1);

	function.SetTerminalOpen(true);
	link.Poll(receiver);
	SIM_EXPECT(record.up);
	SIM_EXPECT(record.reports == 2);

	link.Poll(receiver);
	SIM_EXPECT(record.reports == 2);

	function.SetConfigured(false);
	link.Poll(receiver);
	SIM_EXPECT(!record.up);
	SIM_EXPECT(record.reports == 3);
}


// A session that ends and starts again between two Polls is a fall and a rise, in that order, although the state is up at both
// Polls. A session change while the link is down is no event.
void TestSessionChangeBetweenPollsIsAFallAndARise() {
	Wire ab;
	Wire ba;
	CdcDouble function(ab, ba);
	CdcLinkType link(function);
	StateRecord record;
	link.SetStateSink(Vub::StateSink(&record, &RecordState));
	FeedRecord feed;
	Vub::Receiver receiver = RecordReceiver(feed);
	function.SetConfigured(true);
	function.SetTerminalOpen(true);
	link.Poll(receiver);
	SIM_EXPECT(record.reports == 2);
	SIM_EXPECT(record.up);

	function.StartNewSession();
	link.Poll(receiver);
	SIM_EXPECT(record.reports == 4);
	SIM_EXPECT(record.history[2] == false);
	SIM_EXPECT(record.history[3] == true);
	SIM_EXPECT(record.up);

	function.SetConfigured(false);
	link.Poll(receiver);
	SIM_EXPECT(record.reports == 5);
	SIM_EXPECT(!record.up);

	function.StartNewSession();
	link.Poll(receiver);
	SIM_EXPECT(record.reports == 5);
	SIM_EXPECT(!record.up);
}


// Poll reads up to the receiver's room, and no more. A room of 0 reads nothing and leaves the bytes queued.
void TestPollReadsUpToRoom() {
	Wire ab;
	Wire ba;
	CdcDouble writer(ab, ba);
	CdcDouble reader(ba, ab);
	writer.SetConfigured(true);
	reader.SetConfigured(true);
	CdcLinkType writerLink(writer);
	CdcLinkType readerLink(reader);

	std::array<uint8, 12> data = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
	SIM_EXPECT(writerLink.Write(data).Value() == 12);

	FeedRecord feed;
	feed.room = 0;
	readerLink.Poll(RecordReceiver(feed));
	SIM_EXPECT(feed.byteCount == 0);
	SIM_EXPECT(ab.Count() == 12);

	feed.room = 5;
	readerLink.Poll(RecordReceiver(feed));
	SIM_EXPECT(feed.byteCount == 5);
	SIM_EXPECT(ab.Count() == 7);

	feed.room = 100;
	readerLink.Poll(RecordReceiver(feed));
	SIM_EXPECT(feed.byteCount == 12);
	SIM_EXPECT(feed.bytes[0] == 1);
	SIM_EXPECT(feed.bytes[11] == 12);
	SIM_EXPECT(ab.Count() == 0);
}


// The stack sees the state of the function: up once DTR is set, and its LinkUp() follows.
using CdcPlainStackA = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Framing<Vub::Cobs>()
		.Link<CdcLinkType>()
		.MaxPayload(32)
		.OnReceive<&ReceiveAtA>();
}>;


void TestStackFollowsTheFunctionState() {
	ResetLinkKit();
	Wire ab;
	Wire ba;
	CdcDouble function(ab, ba);
	CdcLinkType link(function);
	CdcPlainStackA stack(link);
	SIM_EXPECT(!stack.LinkUp());

	function.SetConfigured(true);
	stack.Process();
	SIM_EXPECT(!stack.LinkUp());

	function.SetTerminalOpen(true);
	stack.Process();
	SIM_EXPECT(stack.LinkUp());
	SIM_EXPECT(stack.LinkDowns() == 0);

	function.SetTerminalOpen(false);
	stack.Process();
	SIM_EXPECT(!stack.LinkUp());
	SIM_EXPECT(stack.LinkDowns() == 1);
}


// Two stacks, one on each function, with COBS. The queues are 32 bytes, so a packet is written in parts, and the rest waits in the
// stack until the peer has read what is queued.
using CdcStackA = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Framing<Vub::Cobs>()
		.Link<CdcLinkType>()
		.MaxPayload(32)
		.OnReceive<&ReceiveAtA>();
}>;


using CdcStackB = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Framing<Vub::Cobs>()
		.Link<CdcLinkType>()
		.MaxPayload(32)
		.OnReceive<&ReceiveAtB>();
}>;


void TestStacksExchangeOverCdcWithFullQueues() {
	ResetLinkKit();
	Wire ab;
	Wire ba;
	CdcDouble functionA(ab, ba);
	CdcDouble functionB(ba, ab);
	functionA.SetConfigured(true);
	functionA.SetTerminalOpen(true);
	functionB.SetConfigured(true);
	functionB.SetTerminalOpen(true);
	CdcLinkType linkA(functionA);
	CdcLinkType linkB(functionB);
	CdcStackA stackA(linkA);
	CdcStackB stackB(linkB);

	for (uint8 id = 0; id < 3; id++) {
		std::array<uint8, 24> payload = LinkPayload(id);
		SIM_EXPECT(stackA.Send(payload) == ResultStatus::ok);
	}

	stackA.Process();
	SIM_EXPECT(ab.Count() == 32);

	for (int round = 0; round < 40; round++) {
		stackA.Process();
		stackB.Process();
	}

	SIM_EXPECT(logAtB.count == 3);
	for (uint8 id = 0; id < 3; id++) {
		std::array<uint8, 24> payload = LinkPayload(id);
		SIM_EXPECT(logAtB.Is(id, payload));
	}

	SIM_EXPECT(stackB.Drops().ringFull == 0);
	SIM_EXPECT(stackA.Drops().sendError == 0);
}


// The delivery layer over the CDC link, with the same queues.
using ReliableCdcStackA = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<Vub::ReliableOf<40, 4>>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(40)
		.Framing<Vub::Cobs>()
		.Link<CdcLinkType>()
		.MaxPayload(40)
		.OnReceive<&ReceiveAtA>()
		.Clock<&LinkClock>();
}>;


using ReliableCdcStackB = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<Vub::ReliableOf<40, 4>>().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(40)
		.Framing<Vub::Cobs>()
		.Link<CdcLinkType>()
		.MaxPayload(40)
		.OnReceive<&ReceiveAtB>()
		.Clock<&LinkClock>();
}>;


void TestReliableStackOverCdc() {
	ResetLinkKit();
	Wire ab;
	Wire ba;
	CdcDouble functionA(ab, ba);
	CdcDouble functionB(ba, ab);
	functionA.SetConfigured(true);
	functionA.SetTerminalOpen(true);
	functionB.SetConfigured(true);
	functionB.SetTerminalOpen(true);
	CdcLinkType linkA(functionA);
	CdcLinkType linkB(functionB);
	ReliableCdcStackA stackA(linkA);
	ReliableCdcStackB stackB(linkB);
	stackA.Find<Vub::ReliableOf<40, 4>>().SetSession(0x1234);
	stackB.Find<Vub::ReliableOf<40, 4>>().SetSession(0x1234);

	for (uint8 id = 0; id < 4; id++) {
		std::array<uint8, 24> payload = LinkPayload(id);
		int attempts = 0;
		while (stackA.Send(payload) != ResultStatus::ok && attempts < 100) {
			stackA.Process();
			stackB.Process();
			linkNowUs += 1000;
			attempts++;
		}

		SIM_EXPECT(attempts < 100);
	}

	for (int round = 0; round < 200; round++) {
		stackA.Process();
		stackB.Process();
		linkNowUs += 1000;
	}

	SIM_EXPECT(logAtB.count == 4);
	for (uint8 id = 0; id < 4; id++) {
		std::array<uint8, 24> payload = LinkPayload(id);
		SIM_EXPECT(logAtB.Is(id, payload));
	}
}


int main() {
	TestWriteReturnsWhatTheRingTakes();
	TestStateIsUpWhileConfiguredAndTerminalOpen();
	TestSessionChangeBetweenPollsIsAFallAndARise();
	TestPollReadsUpToRoom();
	TestStackFollowsTheFunctionState();
	TestStacksExchangeOverCdcWithFullQueues();
	TestReliableStackOverCdc();
	return SimFinish("TestVubCdcLink");
}
