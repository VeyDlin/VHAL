#include "SimCheck.h"
#include "../../BLE/.test/FakeBLEAdapter.h"
#include <Protocols/VUB/Builder.h>
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Link/BleLink.h>
#include <Protocols/VUB/LinkState.h>
#include <Protocols/VUB/LinkTraits.h>
#include <Protocols/VUB/Receiver.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The BLE link over the fake adapter. A test plays the peer: its remote writes go to the link's RX, and the link's notifications are read
// from the fake's log. Two peers, each with its own RX and TX, are a connection: what one side notifies is written into the other's RX.


constexpr BLEAdapter::ConnectionHandle linkPeer = 1;
constexpr BLEAdapter::ConnectionHandle otherPeer = 2;


// The clock of the stacks, in microseconds. The tests set it.
inline uint32 bleNowUs = 0;


inline uint32 BleClock() {
	return bleNowUs;
}


// One side of a BLE connection: an adapter, the RX and TX characteristics, and the link over them.
template<std::size_t RxBufferBytes = 128, std::size_t MaxPacketBytes = 128>
struct BlePeerOf {
	FakeBLEAdapter adapter;
	BLEAdapter::CharacteristicStatic<20> rx{ BLEAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
	BLEAdapter::CharacteristicStatic<20> tx{ BLEAdapter::Uuid(0x4244), { .notify = true } };
	VUB::BleLink<RxBufferBytes, MaxPacketBytes> link{ adapter, rx, tx };


	BlePeerOf() {
		adapter.SetStarted(true);
	}


	// The central connects and subscribes to TX, as a phone does.
	void Connect(BLEAdapter::ConnectionHandle connection) {
		adapter.Raise(BLEAdapter::Event::Connected, connection);
	}


	void Subscribe(BLEAdapter::ConnectionHandle connection, bool notify) {
		tx.onSubscribe(connection, notify, false);
	}


	void Disconnect(BLEAdapter::ConnectionHandle connection) {
		adapter.Raise(BLEAdapter::Event::Disconnected, connection);
	}


	// A write of the peer to RX, as the port stores it and runs onWrite.
	void Write(std::span<const uint8> bytes, BLEAdapter::ConnectionHandle connection) {
		adapter.RemoteWrite(rx, bytes, connection);
	}
};


using Peer = BlePeerOf<>;


// The bytes of one notification, as a span.
std::span<const uint8> NotificationBytes(const FakeBLEAdapter::Notification& notification) {
	return std::span<const uint8>(notification.value.data(), notification.value.size());
}


// Carries the notifications that the first peer has not carried yet into the second peer's RX, as writes of the connection.
struct Carrier {
	std::size_t carried = 0;


	void Carry(Peer& from, Peer& to, BLEAdapter::ConnectionHandle connection) {
		while (carried < from.adapter.notifications.size()) {
			to.Write(NotificationBytes(from.adapter.notifications[carried]), connection);
			carried++;
		}
	}
};


// What a state sink was told, as the stack's record of the link.
struct StateRecord {
	bool up = false;
	uint32 reports = 0;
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


// What a receiver was given: the bytes, in order, and the room it reports.
struct BleFeed {
	std::vector<uint8> bytes;
	std::size_t room = 1000;
};


void FeedBle(void* owner, std::span<const uint8> bytes) {
	BleFeed* feed = static_cast<BleFeed*>(owner);
	feed->bytes.insert(feed->bytes.end(), bytes.begin(), bytes.end());
}


void FeedBlePacket(void* /*owner*/, std::span<const uint8> /*packet*/) {
}


std::size_t RoomBle(void* owner) {
	return static_cast<BleFeed*>(owner)->room;
}


VUB::Receiver BleReceiver(BleFeed& feed) {
	return VUB::Receiver(&feed, &FeedBle, &FeedBlePacket, &RoomBle);
}


// The link is a stream and reports its state; it is not framed and not reliable.
using BleLinkType = VUB::BleLink<128, 128>;


static_assert(VUB::StreamLink<BleLinkType>);
static_assert(VUB::PollingLink<BleLinkType>);
static_assert(VUB::ReportingLink<BleLinkType>);
static_assert(!VUB::ReceivingLink<BleLinkType>);
static_assert(!VUB::PacketLink<BleLinkType>);
static_assert(BleLinkType::traits.reportsState);
static_assert(!BleLinkType::traits.reliable);
static_assert(!BleLinkType::traits.framed);
static_assert(BleLinkType::traits.duplex == VUB::Duplex::Full);
static_assert(BleLinkType::traits.maxPacket == 128);


// The state is sampled in the link's Poll, which the stack's Process calls. A test samples it by polling with no room.
void SampleState(Peer& peer) {
	BleFeed scratch;
	scratch.room = 0;
	peer.link.Poll(VUB::Receiver(&scratch, &FeedBle, &FeedBlePacket, &RoomBle));
}


// Write is refused, and takes nothing, while no central is subscribed: the link is down.
void TestWriteIsDownUntilSubscribed() {
	Peer peer;
	std::array<uint8, 8> data{};

	SIM_EXPECT(peer.link.Write(data).Value() == 0);
	peer.Connect(linkPeer);
	SIM_EXPECT(peer.link.Write(data).Value() == 0);
	peer.Subscribe(linkPeer, true);
	SIM_EXPECT(peer.link.Write(data).Value() == 8);
	SIM_EXPECT(peer.adapter.notifications.size() == 1);
}


// A subscription without notify or indicate is not a subscription: the link stays down.
void TestUnsubscribeIsDown() {
	Peer peer;
	StateRecord record;
	peer.link.SetStateSink(VUB::StateSink(&record, &RecordState));
	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	BleFeed feed;
	VUB::Receiver receiver = BleReceiver(feed);
	peer.link.Poll(receiver);
	SIM_EXPECT(record.up);

	peer.Subscribe(linkPeer, false);
	peer.link.Poll(receiver);
	SIM_EXPECT(!record.up);
	SIM_EXPECT(record.reports == 3);
}


// A write is cut into chunks of 20 bytes, sent in order; the last chunk carries the rest.
void TestWriteSendsTwentyByteChunksInOrder() {
	Peer peer;
	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	std::array<uint8, 45> data{};
	for (std::size_t index = 0; index < data.size(); index++) {
		data[index] = static_cast<uint8>(index + 1);
	}

	SIM_EXPECT(peer.link.Write(data).Value() == 45);
	SIM_EXPECT(peer.adapter.notifications.size() == 3);
	SIM_EXPECT(peer.adapter.notifications[0].value.size() == 20);
	SIM_EXPECT(peer.adapter.notifications[1].value.size() == 20);
	SIM_EXPECT(peer.adapter.notifications[2].value.size() == 5);

	std::vector<uint8> joined;
	for (const FakeBLEAdapter::Notification& notification : peer.adapter.notifications) {
		joined.insert(joined.end(), notification.value.begin(), notification.value.end());
	}

	SIM_EXPECT(SameBytes(joined, std::span<const uint8>(data)));
}


// The adapter refuses the second chunk with busy: Write returns the first chunk's bytes, and the next call sends the rest, in order.
void TestBusyKeepsTheRestAndResumes() {
	Peer peer;
	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	peer.adapter.failNotifyCall = 2;
	std::array<uint8, 50> data{};
	for (std::size_t index = 0; index < data.size(); index++) {
		data[index] = static_cast<uint8>(index * 3);
	}

	std::size_t sent = peer.link.Write(data).Value();
	SIM_EXPECT(sent == 20);
	SIM_EXPECT(peer.adapter.notifications.size() == 1);

	std::size_t again = peer.link.Write(std::span<const uint8>(data).subspan(sent)).Value();
	SIM_EXPECT(again == 30);
	SIM_EXPECT(peer.adapter.notifications.size() == 3);

	std::vector<uint8> joined;
	for (const FakeBLEAdapter::Notification& notification : peer.adapter.notifications) {
		joined.insert(joined.end(), notification.value.begin(), notification.value.end());
	}

	SIM_EXPECT(SameBytes(joined, std::span<const uint8>(data)));
}


// Chunks are 20 bytes even when TX holds more.
// A TX characteristic that holds 64 bytes does not make the chunks longer: the link still notifies at most 20 bytes at a time.
void TestChunkStaysTwentyBytesWithLargerTx() {
	FakeBLEAdapter adapter;
	adapter.SetStarted(true);
	BLEAdapter::CharacteristicStatic<20> rx{ BLEAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
	BLEAdapter::CharacteristicStatic<64> tx{ BLEAdapter::Uuid(0x4244), { .notify = true } };
	VUB::BleLink<> link(adapter, rx, tx);
	adapter.Raise(BLEAdapter::Event::Connected, linkPeer);
	tx.onSubscribe(linkPeer, true, false);
	std::array<uint8, 45> data{};
	SIM_EXPECT(link.Write(data).Value() == 45);
	SIM_EXPECT(adapter.notifications.size() == 3);
	SIM_EXPECT(adapter.notifications[0].value.size() == 20);
	SIM_EXPECT(adapter.notifications[1].value.size() == 20);
	SIM_EXPECT(adapter.notifications[2].value.size() == 5);
}



// Bytes written by the peer come out of Poll in order, and no more than the receiver's room is fed in one Poll.
void TestPollFeedsInOrderUpToRoom() {
	Peer peer;
	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	std::array<uint8, 20> first{};
	std::array<uint8, 12> second{};
	for (std::size_t index = 0; index < first.size(); index++) {
		first[index] = static_cast<uint8>(index);
	}

	for (std::size_t index = 0; index < second.size(); index++) {
		second[index] = static_cast<uint8>(100 + index);
	}

	peer.Write(first, linkPeer);
	peer.Write(second, linkPeer);

	BleFeed feed;
	feed.room = 25;
	VUB::Receiver receiver = BleReceiver(feed);
	peer.link.Poll(receiver);
	SIM_EXPECT(feed.bytes.size() == 25);

	feed.room = 1000;
	peer.link.Poll(receiver);
	SIM_EXPECT(feed.bytes.size() == 32);
	SIM_EXPECT(feed.bytes[0] == 0);
	SIM_EXPECT(feed.bytes[19] == 19);
	SIM_EXPECT(feed.bytes[20] == 100);
	SIM_EXPECT(feed.bytes[31] == 111);

	peer.link.Poll(receiver);
	SIM_EXPECT(feed.bytes.size() == 32);
}


// A write from a connection other than the central is dropped, and so is a subscription of it.
void TestOtherConnectionsAreIgnored() {
	Peer peer;
	StateRecord record;
	peer.link.SetStateSink(VUB::StateSink(&record, &RecordState));
	peer.Connect(linkPeer);
	peer.Connect(otherPeer);
	peer.Subscribe(otherPeer, true);
	SIM_EXPECT(!record.up);

	std::array<uint8, 4> data{ 1, 2, 3, 4 };
	peer.Write(data, otherPeer);
	peer.Subscribe(linkPeer, true);
	SampleState(peer);
	SIM_EXPECT(record.up);
	peer.Write(data, linkPeer);

	BleFeed feed;
	VUB::Receiver receiver = BleReceiver(feed);
	peer.link.Poll(receiver);
	SIM_EXPECT(feed.bytes.size() == 4);
	SIM_EXPECT(peer.link.DroppedChunks() == 1);
}


// A disconnect ends the session: the bytes not yet read are dropped, the state falls, and a new session starts empty.
void TestDisconnectDropsTheSession() {
	Peer peer;
	StateRecord record;
	peer.link.SetStateSink(VUB::StateSink(&record, &RecordState));
	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	std::array<uint8, 6> data{ 9, 9, 9, 9, 9, 9 };
	peer.Write(data, linkPeer);

	peer.Disconnect(linkPeer);
	SampleState(peer);
	SIM_EXPECT(!record.up);

	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	SampleState(peer);
	SIM_EXPECT(record.up);

	BleFeed feed;
	VUB::Receiver receiver = BleReceiver(feed);
	peer.link.Poll(receiver);
	SIM_EXPECT(feed.bytes.empty());
}


// A session that ends and starts again between two Polls is a fall and then a rise, although the link is up at both Polls.
void TestSessionRestartBetweenPollsIsAFallAndARise() {
	Peer peer;
	StateRecord record;
	peer.link.SetStateSink(VUB::StateSink(&record, &RecordState));
	BleFeed feed;
	VUB::Receiver receiver = BleReceiver(feed);
	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	peer.link.Poll(receiver);
	SIM_EXPECT(record.reports == 2);
	SIM_EXPECT(record.up);

	peer.Disconnect(linkPeer);
	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	peer.link.Poll(receiver);
	SIM_EXPECT(record.reports == 4);
	SIM_EXPECT(record.history[2] == false);
	SIM_EXPECT(record.history[3] == true);
	SIM_EXPECT(record.up);
}


// The receive ring holds RxBufferBytes. A chunk that does not fit whole is dropped and counted; a chunk that fits is kept.
void TestFullRingDropsWholeChunks() {
	BlePeerOf<40, 128> peer;
	peer.Connect(linkPeer);
	peer.Subscribe(linkPeer, true);
	std::array<uint8, 16> chunk{};

	peer.Write(chunk, linkPeer);
	peer.Write(chunk, linkPeer);
	peer.Write(chunk, linkPeer);
	SIM_EXPECT(peer.link.DroppedChunks() == 1);
}


// The payloads a stack hands up, in order. Each side keeps its own.
struct BleLog {
	std::vector<std::vector<uint8>> payloads;
};


BleLog logAtA;
BleLog logAtB;


void ReceiveAtA(const VUB::Meta&, std::span<const uint8> payload) {
	logAtA.payloads.emplace_back(payload.begin(), payload.end());
}


void ReceiveAtB(const VUB::Meta&, std::span<const uint8> payload) {
	logAtB.payloads.emplace_back(payload.begin(), payload.end());
}


// The stacks of the end-to-end test: Reliable with a 96-byte payload, CRC-16 and COBS over the BLE link.
using BleStackA = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<VUB::ReliableOf<96, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(96)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<BleLinkType>()
		.MaxPayload(96)
		.OnReceive<&ReceiveAtA>()
		.Clock<&BleClock>();
}>;


using BleStackB = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.SendQueue(4)
		.Layer<VUB::ReliableOf<96, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4).PayloadBytes(96)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<BleLinkType>()
		.MaxPayload(96)
		.OnReceive<&ReceiveAtB>()
		.Clock<&BleClock>();
}>;



// Sends a 90-byte payload from A to B over the connection, with the link's notifications carried both ways, and checks it arrives once and
// whole. A chunk the adapter refuses with busy is sent again, and the stack's Reliable keeps the frame in order.
void TestStacksExchangeAPayloadOverBle() {
	Peer peerA;
	Peer peerB;
	peerA.Connect(linkPeer);
	peerA.Subscribe(linkPeer, true);
	peerB.Connect(linkPeer);
	peerB.Subscribe(linkPeer, true);
	BleStackA stackA(peerA.link);
	BleStackB stackB(peerB.link);
	logAtA.payloads.clear();
	logAtB.payloads.clear();
	peerA.adapter.failNotifyCall = 3;

	std::array<uint8, 90> payload{};
	for (std::size_t index = 0; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(index * 7 + 1);
	}

	SIM_EXPECT(stackA.Send(payload) == ResultStatus::ok);
	Carrier aToB;
	Carrier bToA;
	for (int round = 0; round < 50; round++) {
		stackA.Process();
		stackB.Process();
		aToB.Carry(peerA, peerB, linkPeer);
		bToA.Carry(peerB, peerA, linkPeer);
		bleNowUs += 1000;
	}

	SIM_EXPECT(logAtB.payloads.size() == 1);
	SIM_EXPECT(logAtB.payloads[0].size() == payload.size());
	SIM_EXPECT(SameBytes(std::span<const uint8>(logAtB.payloads[0]), std::span<const uint8>(payload)));
}


int main() {
	TestWriteIsDownUntilSubscribed();
	TestUnsubscribeIsDown();
	TestWriteSendsTwentyByteChunksInOrder();
	TestChunkStaysTwentyBytesWithLargerTx();
	TestBusyKeepsTheRestAndResumes();
	TestPollFeedsInOrderUpToRoom();
	TestOtherConnectionsAreIgnored();
	TestDisconnectDropsTheSession();
	TestSessionRestartBetweenPollsIsAFallAndARise();
	TestFullRingDropsWholeChunks();
	TestStacksExchangeAPayloadOverBle();
	return SimFinish("TestVubBleLink");
}
