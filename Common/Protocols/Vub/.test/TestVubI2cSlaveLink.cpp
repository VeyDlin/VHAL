#include <VHAL.h>
#include "SimCheck.h"
#include "I2cDoubles.h"
#include <Protocols/Vub/Blocks.h>
#include <Protocols/Vub/Link/I2cLinkWire.h>
#include <Protocols/Vub/Link/I2cSlaveLink.h>
#include <Protocols/Vub/LinkTraits.h>
#include <Protocols/Vub/Receiver.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <vector>


// The VUB I2C slave link over the fake slave port. A status read is a write of the command 0x01, then a read; a frame read is a write of
// 0x02, then a read. The packet and drop commands are writes. The receiver is PacketRecordReceiver, whose room the test sets.


using Link = Vub::I2cSlaveLink<FakeI2cSlavePort>;
using PinnedLink = Vub::I2cSlaveLink<FakeI2cSlavePort, 64, FakeReadyLine>;


static_assert(Vub::PacketLink<Link>);
static_assert(Vub::ReceivingLink<Link>);
static_assert(Vub::ReadyLink<Link>);
static_assert(!Vub::PollingLink<Link>);
static_assert(!Vub::ReportingLink<Link>);
static_assert(!Vub::StreamLink<Link>);
static_assert(Link::traits.framed);
static_assert(!Link::traits.reliable);
static_assert(!Link::traits.reportsState);
static_assert(Link::traits.duplex == Vub::Duplex::Half);
static_assert(Link::traits.starts == Vub::Initiator::Polled);
static_assert(Link::traits.maxPacket == 64);


// The bytes of a list, as a vector to compare with what a read returned.
std::vector<uint8> BytesOf(std::initializer_list<uint8> values) {
	return std::vector<uint8>(values);
}


// A status read: the command 0x01, then a read of the 3 status bytes.
std::vector<uint8> ReadStatus(FakeI2cSlavePort& port) {
	port.Write({0x01}, false);
	return port.Read(3);
}


// A frame read: the command 0x02, then a read of count bytes.
std::vector<uint8> ReadFrame(FakeI2cSlavePort& port, std::size_t count) {
	port.Write({0x02}, false);
	return port.Read(count);
}


// The traits and the concepts are checked above. Send, Ready, busy and invalid: a packet is taken once until it goes, and 0 bytes or
// more than MaxPacket are refused on a link with nothing pending.
void TestSendAndReady() {
	FakeI2cSlavePort port;
	Link link(port);
	SIM_EXPECT(link.Ready());

	std::array<uint8, 5> packet = {1, 2, 3, 4, 5};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(!link.Ready());
	SIM_EXPECT(link.Send(packet) == ResultStatus::busy);

	FakeI2cSlavePort freshPort;
	Link fresh(freshPort);
	std::span<const uint8> none;
	SIM_EXPECT(fresh.Send(none) == ResultStatus::invalidParameter);
	std::array<uint8, 65> tooLong{};
	SIM_EXPECT(fresh.Send(tooLong) == ResultStatus::invalidParameter);
	SIM_EXPECT(fresh.Ready());
}


// The status is the length (2 bytes, little-endian) and the flags: receiveFree is set while the receiver has room. A read of 5 bytes of
// the status ends in 0xFF.
void TestStatusSnapshot() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	SIM_EXPECT(ReadStatus(port) == BytesOf({0, 0, 0x01}));

	std::array<uint8, 5> packet = {1, 2, 3, 4, 5};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(ReadStatus(port) == BytesOf({5, 0, 0x01}));

	record.room = 0;
	SIM_EXPECT(ReadStatus(port) == BytesOf({5, 0, 0x00}));

	record.room = 4;
	port.Write({0x01}, false);
	std::vector<uint8> wideStatus = port.Read(5);
	SIM_EXPECT(wideStatus == BytesOf({5, 0, 0x01, 0xFF, 0xFF}));
}


// A length of 300 is sent as 0x2C then 0x01: the length is little-endian.
void TestStatusLengthIsLittleEndian() {
	FakeI2cSlavePort port;
	Vub::I2cSlaveLink<FakeI2cSlavePort, 300> link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::array<uint8, 300> packet{};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(ReadStatus(port) == BytesOf({0x2C, 0x01, 0x01}));
}


// A frame read serves the pending packet from its first byte; a read past its end gives 0xFF.
void TestFrameServesThePendingPacket() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	std::vector<uint8> frame = ReadFrame(port, 5);
	SIM_EXPECT(frame == BytesOf({1, 2, 3, 0xFF, 0xFF}));
}


// A frame read keeps the packet until the next command byte. A status command after it lets the packet go, and the status then shows 0.
void TestLetGoAtTheNextCommand() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(ReadFrame(port, 3) == BytesOf({1, 2, 3}));
	SIM_EXPECT(!link.Ready());

	port.Write({0x01});
	SIM_EXPECT(link.Ready());
	SIM_EXPECT(ReadStatus(port) == BytesOf({0, 0, 0x01}));
}


// A frame read ended by an error is retried with a frame command, and gets the same bytes; the packet is still pending.
void TestFailedFrameReadIsRetried() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	port.Write({0x02}, false);
	std::vector<uint8> cut = port.Read(1, false);
	port.RaiseError(FakeI2cError::MisplacedStartStop);
	SIM_EXPECT(cut == BytesOf({1}));

	SIM_EXPECT(ReadFrame(port, 3) == BytesOf({1, 2, 3}));
	SIM_EXPECT(!link.Ready());
}


// A frame command with no read keeps the packet: a status command after it does not let go, since no frame read of it was served.
void TestFrameCommandWithoutReadKeepsThePacket() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	port.Write({0x02});
	port.Write({0x01});
	SIM_EXPECT(!link.Ready());
	SIM_EXPECT(ReadFrame(port, 3) == BytesOf({1, 2, 3}));
}


// The drop command lets the pending packet go whether or not a frame read of it was served.
void TestDropLetsGoAlways() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	port.Write({0x04});
	SIM_EXPECT(link.Ready());
}


// A port that fills its transmit buffer ahead: the frame read's 16 filled bytes are the packet's first bytes, and a read with no command
// byte does not let the packet go. Only a command byte does.
void TestFillAheadSlave() {
	FakeI2cSlavePort port;
	port.fillAheadBytes = 16;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(ReadFrame(port, 3) == BytesOf({1, 2, 3}));

	std::vector<uint8> again = port.Read(3);
	SIM_EXPECT(again == BytesOf({1, 2, 3}));
	SIM_EXPECT(!link.Ready());

	port.Write({0x01});
	SIM_EXPECT(link.Ready());
}


// A packet is pending and no frame read has been served. A status command and its read on a port that fills ahead do not let the packet
// go: only the let-go of a frame read's flag does.
void TestFillAheadStatusKeepsAPendingPacket() {
	FakeI2cSlavePort port;
	port.fillAheadBytes = 16;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(ReadStatus(port) == BytesOf({3, 0, 0x01}));
	SIM_EXPECT(!link.Ready());
}


// A packet write is delivered at its stop.
void TestPacketDeliveredAtStop() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	port.Write({0x03, 9, 8, 7});
	SIM_EXPECT(record.packets.size() == 1);
	SIM_EXPECT(record.packets[0] == BytesOf({9, 8, 7}));
}


// What a receiver saw at each feed: the packets, and the port's onSlaveWrite count at the moment each was fed.
struct RepeatedStartRecord {
	const FakeI2cSlavePort* port = nullptr;
	std::vector<std::vector<uint8>> packets;
	std::vector<uint32> writeCallsAtFeed;
};


void FeedRepeatedStartRecord(void* owner, std::span<const uint8> packet) {
	RepeatedStartRecord* record = static_cast<RepeatedStartRecord*>(owner);
	record->packets.emplace_back(packet.begin(), packet.end());
	record->writeCallsAtFeed.push_back(record->port->slaveWriteCalls);
}


std::size_t RoomOfRepeatedStartRecord(void* owner) {
	RepeatedStartRecord* record = static_cast<RepeatedStartRecord*>(owner);
	return record->port != nullptr ? 4 : 0;
}


// A packet write with no stop is delivered at the next address match, a repeated START. Before that match it is not delivered, and the
// feed runs before the read's first byte is served: the port has served no onSlaveWrite byte when the packet is fed.
void TestPacketDeliveredAtRepeatedStart() {
	FakeI2cSlavePort port;
	Link link(port);
	RepeatedStartRecord record;
	record.port = &port;
	link.SetReceiver(Vub::Receiver(&record, nullptr, &FeedRepeatedStartRecord, &RoomOfRepeatedStartRecord));

	port.Write({0x03, 9, 8, 7}, false);
	SIM_EXPECT(record.packets.empty());

	std::vector<uint8> readByte = port.Read(1);
	SIM_EXPECT(record.packets.size() == 1);
	SIM_EXPECT(record.packets[0] == BytesOf({9, 8, 7}));
	SIM_EXPECT(record.writeCallsAtFeed.size() == 1);
	SIM_EXPECT(record.writeCallsAtFeed[0] == 0);
	SIM_EXPECT(port.slaveWriteCalls == 1);
	SIM_EXPECT(readByte == BytesOf({0xFF}));
}


// A packet of MaxPacketBytes (64) is delivered. One byte more is too long: it is not delivered, and it is counted.
void TestPacketOfMaxPacketIsDelivered() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	std::vector<uint8> writeBytes = {0x03};
	for (std::size_t index = 0; index < 64; index++) {
		writeBytes.push_back(static_cast<uint8>(index + 1));
	}

	port.Write(writeBytes);
	SIM_EXPECT(record.packets.size() == 1);
	SIM_EXPECT(record.packets[0].size() == 64);
	SIM_EXPECT(link.DroppedTooLong() == 0);

	std::vector<uint8> tooLongWrite = writeBytes;
	tooLongWrite.push_back(0x41);
	port.Write(tooLongWrite);
	SIM_EXPECT(record.packets.size() == 1);
	SIM_EXPECT(link.DroppedTooLong() == 1);
}


// A packet write when the receiver has no room is dropped and counted.
void TestNoRoomDrops() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	record.room = 0;
	link.SetReceiver(PacketRecordReceiver(record));

	port.Write({0x03, 1, 2});
	SIM_EXPECT(record.packets.empty());
	SIM_EXPECT(link.DroppedNoRoom() == 1);
	SIM_EXPECT(link.DroppedTooLong() == 0);
}


// An error ends an open packet write: nothing is delivered, and the error is not counted, since no packet was received.
void TestErrorDropsTheOpenWrite() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	port.Write({0x03, 1, 2}, false);
	port.RaiseError(FakeI2cError::MisplacedStartStop);
	SIM_EXPECT(record.packets.empty());
	SIM_EXPECT(link.DroppedTooLong() == 0);
	SIM_EXPECT(link.DroppedNoRoom() == 0);
}


// A packet write of the command alone has no packet: nothing is delivered, and nothing is counted.
void TestEmptyPacketWriteIsIgnored() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	port.Write({0x03});
	SIM_EXPECT(record.packets.empty());
	SIM_EXPECT(link.DroppedTooLong() == 0);
	SIM_EXPECT(link.DroppedNoRoom() == 0);
}


// An unknown command delivers nothing, and the read after it returns 0xFF. With a frame read of the pending packet done, it lets go.
void TestUnknownCommand() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));

	port.Write({0x7E, 1, 2});
	SIM_EXPECT(record.packets.empty());
	std::vector<uint8> readByte = port.Read(1);
	SIM_EXPECT(readByte == BytesOf({0xFF}));

	FakeI2cSlavePort heldPort;
	Link heldLink(heldPort);
	PacketRecord heldRecord;
	heldLink.SetReceiver(PacketRecordReceiver(heldRecord));
	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(heldLink.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(ReadFrame(heldPort, 3) == BytesOf({1, 2, 3}));
	heldPort.Write({0x7E});
	SIM_EXPECT(heldLink.Ready());
}


// The ready line is false after construction, true while a packet is pending, and false once the packet lets go.
void TestReadyLine() {
	FakeI2cSlavePort port;
	FakeReadyLine line;
	PinnedLink link(port, line);
	PacketRecord record;
	SIM_EXPECT(!line.state);

	link.SetReceiver(PacketRecordReceiver(record));
	std::array<uint8, 3> packet = {1, 2, 3};
	SIM_EXPECT(link.Send(packet) == ResultStatus::ok);
	SIM_EXPECT(line.state);

	SIM_EXPECT(ReadFrame(port, 3) == BytesOf({1, 2, 3}));
	SIM_EXPECT(line.state);

	port.Write({0x01});
	SIM_EXPECT(!line.state);
	SIM_EXPECT(link.Ready());
}


// An attach installs the callbacks, then listens. A listen that is refused gives its status. A detach stops the listen, then removes the
// callbacks.
void TestReceiverAttachAndDetach() {
	FakeI2cSlavePort port;
	Link link(port);
	PacketRecord record;
	link.SetReceiver(PacketRecordReceiver(record));
	SIM_EXPECT(port.callbacksAtListenOn);
	SIM_EXPECT(port.listening);
	SIM_EXPECT(link.ReceiveStatus() == ResultStatus::ok);

	FakeI2cSlavePort busyPort;
	busyPort.listenResult = ResultStatus::busy;
	Link busyLink(busyPort);
	busyLink.SetReceiver(PacketRecordReceiver(record));
	SIM_EXPECT(busyLink.ReceiveStatus() == ResultStatus::busy);
	SIM_EXPECT(!busyPort.listening);

	link.SetReceiver(Vub::Receiver());
	SIM_EXPECT(port.callbacksAtListenOff);
	SIM_EXPECT(!port.listening);
	SIM_EXPECT(!port.HasCallbacks());
}


// A link that goes while it has a receiver stops the listen and removes the callbacks.
void TestDestructorDetaches() {
	FakeI2cSlavePort port;
	PacketRecord record;
	{
		Link link(port);
		link.SetReceiver(PacketRecordReceiver(record));
		SIM_EXPECT(port.listening);
	}

	SIM_EXPECT(!port.listening);
	SIM_EXPECT(!port.HasCallbacks());
}


int main() {
	TestSendAndReady();
	TestStatusSnapshot();
	TestStatusLengthIsLittleEndian();
	TestFrameServesThePendingPacket();
	TestLetGoAtTheNextCommand();
	TestFailedFrameReadIsRetried();
	TestFrameCommandWithoutReadKeepsThePacket();
	TestDropLetsGoAlways();
	TestFillAheadSlave();
	TestFillAheadStatusKeepsAPendingPacket();
	TestPacketDeliveredAtStop();
	TestPacketDeliveredAtRepeatedStart();
	TestPacketOfMaxPacketIsDelivered();
	TestNoRoomDrops();
	TestErrorDropsTheOpenWrite();
	TestEmptyPacketWriteIsIgnored();
	TestUnknownCommand();
	TestReadyLine();
	TestReceiverAttachAndDetach();
	TestDestructorDetaches();
	return SimFinish("TestVubI2cSlaveLink");
}
