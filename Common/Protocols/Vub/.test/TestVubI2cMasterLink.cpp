#include <VHAL.h>
#include "SimCheck.h"
#include "I2cDoubles.h"
#include <Protocols/Vub/Blocks.h>
#include <Protocols/Vub/Link/I2cLinkWire.h>
#include <Protocols/Vub/Link/I2cMasterBus.h>
#include <Protocols/Vub/Link/I2cMasterLink.h>
#include <Protocols/Vub/LinkState.h>
#include <Protocols/Vub/LinkTraits.h>
#include <Protocols/Vub/Receiver.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <vector>


// The VUB I2C master link over the fake master port, on the fake bus, with a scripted slave at 0x42. Each test sets System::tickLow itself:
// the link's status is due by time, so a test that needs a status again advances the tick by idlePollMs (2). A status read runs when the
// test calls bus.Step(), or bus.Run() for a read whose end the test holds back.


using Link = Vub::I2cMasterLink<FakeI2cMasterPort>;
using PinnedLink = Vub::I2cMasterLink<FakeI2cMasterPort, 64, FakeReadyLine>;


static_assert(Vub::PacketLink<Link>);
static_assert(Vub::PollingLink<Link>);
static_assert(Vub::ReadyLink<Link>);
static_assert(Vub::ReportingLink<Link>);
static_assert(!Vub::ReceivingLink<Link>);
static_assert(!Vub::StreamLink<Link>);
static_assert(Link::traits.framed);
static_assert(!Link::traits.reliable);
static_assert(Link::traits.reportsState);
static_assert(!Link::traits.connectionIsPeer);
static_assert(Link::traits.duplex == Vub::Duplex::Half);
static_assert(Link::traits.starts == Vub::Initiator::Self);
static_assert(Link::traits.maxPacket == 64);
static_assert(Vub::PacketLink<PinnedLink>);
static_assert(Vub::PollingLink<PinnedLink>);


constexpr uint8 slaveAddress = 0x42;


// The state a link reports into: how many reports came, and the last state.
struct StateRecord {
	uint32 reports = 0;
	bool lastUp = false;
};


void RecordState(void* owner, bool up) {
	StateRecord* record = static_cast<StateRecord*>(owner);
	record->reports++;
	record->lastUp = up;
}


// The bus, a slave at slaveAddress with the scripted registers, and the master port on the bus. The members are built in this order.
struct LinkRig {
	FakeI2cBus bus;
	FakeI2cSlavePort slavePort;
	ScriptedI2cSlave slave{slavePort};
	FakeI2cMasterPort port{bus};
	Vub::I2cMasterBus<FakeI2cMasterPort> masterBus{port};


	LinkRig() {
		bus.AttachSlave(slaveAddress, slavePort);
	}
};


// The bytes of a list, as a vector to compare with what the port or a receiver was given.
std::vector<uint8> BytesOf(std::initializer_list<uint8> values) {
	return std::vector<uint8>(values);
}


// Up: the slave holds status (0, 0), one status read is run and its end taken. The second Poll takes the end, so the link is up.
template<typename LinkType>
void BringUp(FakeI2cBus& bus, ScriptedI2cSlave& slave, LinkType& link, Vub::Receiver receiver) {
	slave.SetStatus(0, 0);
	link.Poll(receiver);
	bus.Step();
	link.Poll(receiver);
}


// A packet is sent, so a status read runs, and the test holds its end back: the bus runs the read and keeps its end.
void StartUnreportedStatus(FakeI2cBus& bus, Link& link) {
	std::array<uint8, 3> packet{1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	bus.Run();
}


// The link is down until the first status read has ended. The state is reported down, Send is busy, and Poll starts a status read.
void TestDownUntilTheFirstStatus() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);

	SIM_EXPECT(state.reports == 1U);
	SIM_EXPECT(!state.lastUp);
	SIM_EXPECT(!link.Ready());
	std::array<uint8, 3> packet{1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::busy);

	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == 1U);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
	SIM_EXPECT(rig.port.lastAddressSize == 1);
	SIM_EXPECT(rig.port.lastSize == 3U);
	SIM_EXPECT(rig.port.lastWasRead);

	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(state.lastUp);
	SIM_EXPECT(state.reports == 2U);
	SIM_EXPECT(link.Ready());
}


// Review Focus 1: a slave that is not listening fails each status, so the link stays down, and the next status is due two ticks after the
// last one ended. Once the slave listens, the next due status brings the link up.
void TestComesUpWhenTheSlaveAppears() {
	System::tickLow = 0;
	LinkRig rig;
	rig.slavePort.SetSlaveListen(false);
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);

	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == 1U);
	SIM_EXPECT(link.FailedTransfers() == 1U);
	SIM_EXPECT(!link.Up());

	System::tickLow = 1;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == 1U);

	System::tickLow = 2;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == 2U);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(link.FailedTransfers() == 2U);
	SIM_EXPECT(!link.Up());

	rig.slavePort.SetSlaveListen(true);
	System::tickLow = 4;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == 3U);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(link.Up());
	SIM_EXPECT(state.lastUp);
}


// Three failed transfers in a row take the link down, and the outgoing packet is dropped and counted. Two failures, a success and two more
// failures leave the link up, since a success starts the count again.
void TestDownAfterFailuresInARow() {
	System::tickLow = 0;
	{
		LinkRig rig;
		StateRecord state;
		PacketRecord packets;
		Link link(rig.masterBus, slaveAddress);
		link.SetStateSink(Vub::StateSink(&state, &RecordState));
		Vub::Receiver receiver = PacketRecordReceiver(packets);
		BringUp(rig.bus, rig.slave, link, receiver);
		std::array<uint8, 3> packet{1, 2, 3};
		SIM_EXPECT(link.Send(packet) == ResultStatus::ok);

		rig.bus.InjectFault(FakeI2cFault::AddressNack);
		rig.bus.Step();
		link.Poll(receiver);
		rig.bus.InjectFault(FakeI2cFault::AddressNack);
		rig.bus.Step();
		link.Poll(receiver);
		SIM_EXPECT(link.Up());
		rig.bus.InjectFault(FakeI2cFault::AddressNack);
		rig.bus.Step();
		link.Poll(receiver);

		SIM_EXPECT(!link.Up());
		SIM_EXPECT(!state.lastUp);
		SIM_EXPECT(link.FailedTransfers() == 3U);
		SIM_EXPECT(link.DroppedOnDown() == 1U);
		SIM_EXPECT(!link.Ready());
	}

	{
		LinkRig rig;
		StateRecord state;
		PacketRecord packets;
		Link link(rig.masterBus, slaveAddress);
		link.SetStateSink(Vub::StateSink(&state, &RecordState));
		Vub::Receiver receiver = PacketRecordReceiver(packets);
		BringUp(rig.bus, rig.slave, link, receiver);
		std::array<uint8, 3> packet{1, 2, 3};
		SIM_EXPECT(link.Send(packet) == ResultStatus::ok);

		rig.bus.InjectFault(FakeI2cFault::AddressNack);
		rig.bus.Step();
		link.Poll(receiver);
		rig.bus.InjectFault(FakeI2cFault::AddressNack);
		rig.bus.Step();
		link.Poll(receiver);
		rig.bus.Step();
		link.Poll(receiver);
		SIM_EXPECT(link.Up());

		System::tickLow = 2;
		link.Poll(receiver);
		rig.bus.InjectFault(FakeI2cFault::AddressNack);
		rig.bus.Step();
		link.Poll(receiver);
		System::tickLow = 4;
		link.Poll(receiver);
		rig.bus.InjectFault(FakeI2cFault::AddressNack);
		rig.bus.Step();
		link.Poll(receiver);

		SIM_EXPECT(link.Up());
		SIM_EXPECT(state.lastUp);
		SIM_EXPECT(link.DroppedOnDown() == 0U);
	}
}


// A busy port starts nothing and counts no failure: the next Poll with the port free starts the status read.
void TestBusyPortIsRetried() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	System::tickLow = 2;
	rig.port.refuseWith = ResultStatus::busy;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == 2U);
	SIM_EXPECT(link.FailedTransfers() == 0U);
	SIM_EXPECT(!rig.masterBus.Busy());
	SIM_EXPECT(!rig.bus.Pending());

	rig.port.refuseWith = ResultStatus::ok;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == 3U);
	SIM_EXPECT(rig.bus.Pending());
	SIM_EXPECT(rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
	SIM_EXPECT(link.FailedTransfers() == 0U);
}


// A start the port refuses with a status other than busy counts as a failed transfer at each step. The third one takes the link down, and
// the next step reports it: the down part of a step runs before the start part, so a count made by a start is seen at the next step.
void TestRefusedStartCountsAsFailure() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	rig.port.refuseWith = ResultStatus::noInit;
	System::tickLow = 2;
	link.Poll(receiver);
	SIM_EXPECT(link.FailedTransfers() == 1U);
	System::tickLow = 4;
	link.Poll(receiver);
	SIM_EXPECT(link.FailedTransfers() == 2U);
	System::tickLow = 6;
	link.Poll(receiver);
	SIM_EXPECT(link.FailedTransfers() == 3U);
	SIM_EXPECT(link.Up());

	rig.port.refuseWith = ResultStatus::ok;
	System::tickLow = 8;
	link.Poll(receiver);
	SIM_EXPECT(!link.Up());
	SIM_EXPECT(!state.lastUp);
	SIM_EXPECT(link.FailedTransfers() == 3U);
	SIM_EXPECT(rig.bus.Pending());
}


// A pending packet longer than MaxPacket is dropped: the next start is a raw write of {0x04}, one byte. After it, DroppedTooLong counts it,
// and a status follows.
void TestTooLongLengthIsDropped() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	rig.slave.SetStatus(70, 1);
	System::tickLow = 2;
	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(!rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastAddressSize == 0);
	SIM_EXPECT(rig.port.lastSize == 1U);
	SIM_EXPECT(rig.port.lastWritten == BytesOf({0x04}));

	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(link.DroppedTooLong() == 1U);
	SIM_EXPECT(rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
	SIM_EXPECT(packets.packets.empty());
}


// A packet waits for a status that shows room: a status that shows none starts no packet write, and the statuses repeat every idlePollMs.
// With room shown, the packet is written as {0x03, the packet}. A second packet waits for a new status as well.
void TestPacketWaitsForFreshReceiveFree() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	std::array<uint8, 3> first{1, 2, 3};
	SIM_EXPECT(link.Send(first) == ResultStatus::ok);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.slave.packets.empty());
	uint32 starts = rig.port.starts;

	System::tickLow = 1;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts);
	System::tickLow = 2;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts + 1U);
	SIM_EXPECT(rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.slave.packets.empty());

	rig.slave.SetStatus(0, 1);
	System::tickLow = 4;
	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.port.lastWritten == BytesOf({3, 1, 2, 3}));
	SIM_EXPECT(rig.port.lastAddressSize == 0);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.slave.packets.size() == 1U);
	SIM_EXPECT(rig.slave.packets[0] == BytesOf({1, 2, 3}));

	rig.slave.SetStatus(0, 0);
	std::array<uint8, 3> second{4, 5, 6};
	SIM_EXPECT(link.Send(second) == ResultStatus::ok);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.slave.packets.size() == 1U);
	SIM_EXPECT(!link.Ready());

	System::tickLow = 6;
	rig.slave.SetStatus(0, 1);
	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.port.lastWritten == BytesOf({3, 4, 5, 6}));
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.slave.packets.size() == 2U);
	SIM_EXPECT(rig.slave.packets[1] == BytesOf({4, 5, 6}));
}


// With a fresh receiveFree, Send starts the packet write before any Poll runs.
void TestSendRunsTheStep() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	rig.slave.SetStatus(0, 1);
	System::tickLow = 2;
	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == 2U);

	uint32 starts = rig.port.starts;
	std::array<uint8, 3> packet{7, 8, 9};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(rig.port.starts == starts + 1U);
	SIM_EXPECT(rig.port.lastWritten == BytesOf({3, 7, 8, 9}));
}


// A packet of 0 bytes or of more than MaxPacket is invalidParameter, whether the link is up or not, and starts nothing.
void TestInvalidSend() {
	System::tickLow = 0;
	LinkRig rig;
	Link link(rig.masterBus, slaveAddress);
	std::span<const uint8> none;
	SIM_EXPECT(link.Send(none) == ResultStatus::invalidParameter);
	std::array<uint8, 65> tooLong{};
	SIM_EXPECT(link.Send(tooLong) == ResultStatus::invalidParameter);
	SIM_EXPECT(rig.port.starts == 0U);

	StateRecord state;
	PacketRecord packets;
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);
	SIM_EXPECT(link.Send(tooLong) == ResultStatus::invalidParameter);
	SIM_EXPECT(link.Send(none) == ResultStatus::invalidParameter);
}


// Up and idle, with the last status at tick 100: at 101 no status is due, and at 102 one is.
void TestIdlePolling() {
	System::tickLow = 100;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	uint32 starts = rig.port.starts;
	System::tickLow = 101;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts);
	System::tickLow = 102;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts + 1U);
	SIM_EXPECT(rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
}


// The idle gap is compared wrap-safe: the last status at 0xFFFFFFFF, and at tick 0 no status is due yet, at tick 1 one is.
void TestIdlePollingAcrossTheTickWrap() {
	System::tickLow = 0xFFFFFFFFU;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	uint32 starts = rig.port.starts;
	System::tickLow = 0;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts);
	System::tickLow = 1;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts + 1U);
}


// The ready line asserted makes a status due at once, at the same tick the last status ended, when the last status showed no packet.
void TestReadyLineMakesStatusDue() {
	System::tickLow = 100;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	FakeReadyLine line;
	PinnedLink link(rig.masterBus, slaveAddress, Vub::I2cMasterLinkSettings(), line);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	uint32 starts = rig.port.starts;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts);
	line.state = true;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts + 1U);
	SIM_EXPECT(rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
}


// After a frame read ends, the step that takes its end starts a status at the same tick: the moved packet makes one due.
void TestMovedPacketMakesStatusDue() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	rig.slave.SetStatus(3, 0);
	rig.slave.SetFrame({1, 2, 3});

	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	rig.bus.Step();
	uint32 starts = rig.port.starts;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts + 1U);
	SIM_EXPECT(rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
	SIM_EXPECT(packets.packets.size() == 1U);
	SIM_EXPECT(packets.packets[0] == BytesOf({1, 2, 3}));
}


// A held frame waits for room: the frame is read but not fed while the receiver has none. A later status that shows a length starts no
// frame read, and a status repeats each idlePollMs. With room, the next Poll feeds the frame.
void TestHeldFrameWaitsForRoom() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	packets.room = 0;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	rig.slave.SetStatus(3, 1);
	rig.slave.SetFrame({4, 5, 6});

	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	rig.bus.Step();
	SIM_EXPECT(rig.port.lastSize == 3U);
	link.Poll(receiver);
	SIM_EXPECT(packets.packets.empty());
	SIM_EXPECT(rig.port.lastAddress == 0x01);

	uint32 starts = rig.port.starts;
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts);
	SIM_EXPECT(packets.packets.empty());

	System::tickLow = 2;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts + 1U);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(packets.packets.empty());

	packets.room = 1;
	link.Poll(receiver);
	SIM_EXPECT(packets.packets.size() == 1U);
	SIM_EXPECT(packets.packets[0] == BytesOf({4, 5, 6}));
}


// A frame read that the bus ends with an error is retried as a frame read: the next start reads with the frame command, and the retry
// delivers the frame.
void TestFailedFrameReadIsRetriedWithFrame() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	rig.slave.SetStatus(3, 0);
	rig.slave.SetFrame({1, 2, 3});

	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	rig.bus.InjectFault(FakeI2cFault::ReadError);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(link.FailedTransfers() == 1U);
	SIM_EXPECT(rig.port.lastWasRead);
	SIM_EXPECT(rig.port.lastAddress == 0x02);
	SIM_EXPECT(rig.port.lastSize == 3U);

	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(packets.packets.size() == 1U);
	SIM_EXPECT(packets.packets[0] == BytesOf({1, 2, 3}));
	SIM_EXPECT(link.Up());
}


// A transfer past transferTimeoutMs is given up: the failure is counted, the bus is stuck, and the link goes down. Before the deadline
// nothing changes. Later Polls start nothing while the bus is stuck. The late end of the transfer frees the bus, and the next due status
// brings the link up.
void TestTransferPastTheDeadline() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);
	StartUnreportedStatus(rig.bus, link);

	System::tickLow = 99;
	uint32 starts = rig.port.starts;
	link.Poll(receiver);
	SIM_EXPECT(link.TransfersPastDeadline() == 0U);
	SIM_EXPECT(link.FailedTransfers() == 0U);
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(state.lastUp);
	SIM_EXPECT(rig.port.starts == starts);

	System::tickLow = 100;
	link.Poll(receiver);
	SIM_EXPECT(link.TransfersPastDeadline() == 1U);
	SIM_EXPECT(link.FailedTransfers() == 1U);
	SIM_EXPECT(rig.masterBus.IsStuck());
	SIM_EXPECT(!link.Up());
	SIM_EXPECT(!state.lastUp);
	SIM_EXPECT(link.DroppedOnDown() == 1U);

	System::tickLow = 102;
	link.Poll(receiver);
	SIM_EXPECT(rig.port.starts == starts);
	SIM_EXPECT(link.FailedTransfers() == 1U);

	rig.bus.ReportEnd();
	SIM_EXPECT(!rig.masterBus.Busy());
	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(link.Up());
	SIM_EXPECT(state.lastUp);
}


// The second way out of a stuck bus: the application resets the port and calls Recovered(). The port's transfer has ended with the
// reset, so the held end of the fake is delivered after Recovered, and the bus ignores it. The next due status then brings the link up.
void TestTransferPastTheDeadlineRecovered() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);
	StartUnreportedStatus(rig.bus, link);

	System::tickLow = 100;
	link.Poll(receiver);
	SIM_EXPECT(rig.masterBus.IsStuck());
	SIM_EXPECT(!state.lastUp);

	System::tickLow = 102;
	rig.masterBus.Recovered();
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(!rig.masterBus.Busy());
	rig.bus.ReportEnd();
	link.Poll(receiver);
	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(link.Up());
	SIM_EXPECT(state.lastUp);
}


// Two links on one bus, at 0x42 and 0x43. The transfer of A runs past its deadline, the bus is stuck, and B goes down at its next Poll.
void TestStuckBusPutsEveryLinkDown() {
	System::tickLow = 0;
	FakeI2cBus bus;
	FakeI2cSlavePort slaveA;
	FakeI2cSlavePort slaveB;
	ScriptedI2cSlave scriptA(slaveA);
	ScriptedI2cSlave scriptB(slaveB);
	FakeI2cMasterPort port(bus);
	Vub::I2cMasterBus<FakeI2cMasterPort> masterBus(port);
	bus.AttachSlave(0x42, slaveA);
	bus.AttachSlave(0x43, slaveB);

	StateRecord stateA;
	StateRecord stateB;
	PacketRecord packets;
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	Link linkA(masterBus, 0x42);
	Link linkB(masterBus, 0x43);
	linkA.SetStateSink(Vub::StateSink(&stateA, &RecordState));
	linkB.SetStateSink(Vub::StateSink(&stateB, &RecordState));
	BringUp(bus, scriptA, linkA, receiver);
	BringUp(bus, scriptB, linkB, receiver);
	SIM_EXPECT(linkA.Up());
	SIM_EXPECT(linkB.Up());

	std::array<uint8, 3> packet{1, 2, 3};
	SIM_EXPECT(linkA.Send(packet) == ResultStatus::ok);
	bus.Run();
	System::tickLow = 100;
	linkA.Poll(receiver);
	SIM_EXPECT(masterBus.IsStuck());
	SIM_EXPECT(!linkA.Up());

	linkB.Poll(receiver);
	SIM_EXPECT(!linkB.Up());
	SIM_EXPECT(!stateB.lastUp);
	SIM_EXPECT(stateB.reports == 3U);
}


// Review Focus 2: a status shows a frame and room for a packet, with a packet waiting. The starts are the status, the frame, then the
// packet. The receiver holds the frame and the slave holds the outgoing packet.
void TestBothDirectionsAtOnce() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	rig.slave.SetStatus(5, 1);
	rig.slave.SetFrame({1, 2, 3, 4, 5});
	std::array<uint8, 3> packet{9, 8, 7};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(rig.port.lastAddress == 0x01);
	SIM_EXPECT(rig.port.lastWasRead);

	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.port.lastAddress == 0x02);
	SIM_EXPECT(rig.port.lastWasRead);

	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(packets.packets.size() == 1U);
	SIM_EXPECT(packets.packets[0] == BytesOf({1, 2, 3, 4, 5}));
	SIM_EXPECT(rig.port.lastWritten == BytesOf({3, 9, 8, 7}));
	SIM_EXPECT(!rig.port.lastWasRead);

	rig.bus.Step();
	link.Poll(receiver);
	SIM_EXPECT(rig.slave.packets.size() == 1U);
	SIM_EXPECT(rig.slave.packets[0] == BytesOf({9, 8, 7}));
	SIM_EXPECT(link.Ready());
}


// A link destroyed while its transfer runs abandons it: the bus is stuck and still busy after the link goes, and the transfer's end, when
// it comes, frees the bus without a crash.
void TestDestroyedLinkAbandonsItsTransfer() {
	System::tickLow = 0;
	LinkRig rig;
	PacketRecord packets;
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	{
		Link link(rig.masterBus, slaveAddress);
		link.Poll(receiver);
		SIM_EXPECT(rig.bus.Pending());
		rig.bus.Run();
		SIM_EXPECT(rig.masterBus.Busy());
	}

	SIM_EXPECT(rig.masterBus.Busy());
	SIM_EXPECT(rig.masterBus.IsStuck());
	rig.bus.ReportEnd();
	SIM_EXPECT(!rig.masterBus.Busy());
}


// An end that is stored when the deadline passes is the transfer's end, not a timeout. The status ends at tick 0 and its end is stored before
// the link's step, so at tick 100 the link finishes the status with it: no past-deadline transfer, no failure, and the bus is not stuck.
void TestEndArrivingAtTheDeadlineIsNotATimeout() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	std::array<uint8, 3> packet{1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	rig.bus.Step();

	System::tickLow = 100;
	link.Poll(receiver);
	SIM_EXPECT(link.TransfersPastDeadline() == 0U);
	SIM_EXPECT(link.FailedTransfers() == 0U);
	SIM_EXPECT(!rig.masterBus.IsStuck());
	SIM_EXPECT(!rig.masterBus.Busy());
	SIM_EXPECT(link.Up());
	SIM_EXPECT(state.lastUp);
}


// The bus no longer holds the link's claim at its deadline, and no end is stored: the link waits for the end and starts nothing. Here the
// test takes the claim away with Abandon, so the claim has no owner, and the end never comes. The link gives the transfer up only after
// another transferTimeoutMs, and counts it as failed, not as a timeout. Note: the bus is stuck throughout, so a start would return busy at
// the bus before it reaches the port; port.starts only shows that the link did not call the bus.
void TestMarkStuckFalseWaitsForAnotherDeadline() {
	System::tickLow = 0;
	LinkRig rig;
	StateRecord state;
	PacketRecord packets;
	Link link(rig.masterBus, slaveAddress);
	link.SetStateSink(Vub::StateSink(&state, &RecordState));
	Vub::Receiver receiver = PacketRecordReceiver(packets);
	BringUp(rig.bus, rig.slave, link, receiver);

	std::array<uint8, 3> packet{1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	rig.masterBus.Abandon(&link);
	uint32 starts = rig.port.starts;

	System::tickLow = 100;
	link.Poll(receiver);
	SIM_EXPECT(link.TransfersPastDeadline() == 0U);
	SIM_EXPECT(link.FailedTransfers() == 0U);
	SIM_EXPECT(!link.Up());

	System::tickLow = 150;
	link.Poll(receiver);
	System::tickLow = 199;
	link.Poll(receiver);
	SIM_EXPECT(link.FailedTransfers() == 0U);
	SIM_EXPECT(rig.port.starts == starts);

	System::tickLow = 200;
	link.Poll(receiver);
	SIM_EXPECT(link.FailedTransfers() == 1U);
	SIM_EXPECT(link.TransfersPastDeadline() == 0U);
	SIM_EXPECT(rig.port.starts == starts);
}


int main() {
	TestDownUntilTheFirstStatus();
	TestComesUpWhenTheSlaveAppears();
	TestDownAfterFailuresInARow();
	TestBusyPortIsRetried();
	TestRefusedStartCountsAsFailure();
	TestTooLongLengthIsDropped();
	TestPacketWaitsForFreshReceiveFree();
	TestSendRunsTheStep();
	TestInvalidSend();
	TestIdlePolling();
	TestIdlePollingAcrossTheTickWrap();
	TestReadyLineMakesStatusDue();
	TestMovedPacketMakesStatusDue();
	TestHeldFrameWaitsForRoom();
	TestFailedFrameReadIsRetriedWithFrame();
	TestTransferPastTheDeadline();
	TestTransferPastTheDeadlineRecovered();
	TestStuckBusPutsEveryLinkDown();
	TestBothDirectionsAtOnce();
	TestDestroyedLinkAbandonsItsTransfer();
	TestEndArrivingAtTheDeadlineIsNotATimeout();
	TestMarkStuckFalseWaitsForAnotherDeadline();
	return SimFinish("TestVubI2cMasterLink");
}
