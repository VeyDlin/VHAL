#include "SimCheck.h"
#include <Drivers/Interface/VUB/Layer/Reliable.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


// The record count of the layer is its fourth template argument, before the options. One record is the layer of a chain without an address
// block; a layer of an address block keeps one record per peer of the block.
static_assert(VUB::Reliable::peerCount == 1);
static_assert(VUB::ReliableOf<40, 4>::peerCount == 1);
static_assert(VUB::ReliableOf<40, 4, false, 2>::peerCount == 2);
static_assert(VUB::ReliableOf<40, 4, true, 3>::peerCount == 3);


// The options are the fifth argument. With the default count they are unchanged, so the layer type is the one of the default options.
static_assert(std::is_same_v<VUB::ReliableOf<40, 4, false, 1, VUB::ReliableOptions<40, 4>{}>, VUB::ReliableOf<40, 4>>);
static_assert(VUB::ReliableOf<40, 4, false, 2, VUB::ReliableOptions<40, 4>{}>::options.retries == 3);


// The outcome of each packet, counted by the first byte of its payload, with the status it got.
inline std::array<uint8, 256> outcomeCount{};
inline std::array<ResultStatus, 256> outcomeStatus{};


void CountOutcome(const VUB::Outcome& outcome) {
	outcomeCount[outcome.payload[0]]++;
	outcomeStatus[outcome.payload[0]] = outcome.status;
}


inline void (*const countOutcome)(const VUB::Outcome&) = &CountOutcome;


// A layer with two records, the window of 4, and the address meta: the peer of a packet is the index of its record.
using Peers = VUB::ReliableOf<40, 4, false, 2, VUB::ReliableOptions<40, 4>{.outcomeFn = &countOutcome}, VUB::AddressMeta>;


// The packets the layer sends from Process, with the peer each one names.
struct SentPacket {
	uint8 peer = 0;
	std::array<uint8, 16> bytes{};
	std::size_t length = 0;
};


struct SentLog {
	std::array<SentPacket, 8> packets{};
	std::size_t count = 0;
};


ResultStatus LogSend(void* owner, std::span<const uint8> packet, const VUB::AddressMeta& meta) {
	SentLog& log = *static_cast<SentLog*>(owner);
	if (log.count < log.packets.size() && packet.size() <= 16) {
		SentPacket& sent = log.packets[log.count];
		sent.peer = meta.peer;
		sent.length = packet.size();
		for (std::size_t at = 0; at < packet.size(); ++at) {
			sent.bytes[at] = packet[at];
		}

		log.count++;
	}

	return ResultStatus::ok;
}


VUB::AddressMeta MetaTo(uint8 peer) {
	VUB::AddressMeta meta{};
	meta.peer = peer;
	return meta;
}


template<typename T>
ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// The sync of a session that starts with boot value 0x1234: flags 0x05, tag 0x65, number 0x012C, base delta 0, boot value, counter 0.
// The sync's acknowledgement carries the sync's tag and number, then the receiver's boot value 0x1234.
constexpr std::array<uint8, 8> SyncBytes = {0x05, 0x65, 0x2C, 0x01, 0x00, 0x34, 0x12, 0x00};
constexpr std::array<uint8, 6> SyncAck = {0x12, 0x65, 0x2C, 0x01, 0x34, 0x12};


// The first data packet of a session is number 0x012D: its flags are 0x01, its sequence is at bytes 2 and 3, its delta at byte 4.
constexpr uint16 FirstDataNumberLow = 0x2D;
constexpr uint16 FirstDataNumberHigh = 0x01;


// An acknowledgement of a data packet of the first number: flags 0x12, the tag of the packet, then its number.
std::array<uint8, 4> DataAck(uint8 tag) {
	return {0x12, tag, FirstDataNumberLow, FirstDataNumberHigh};
}


// Each peer's sync goes out on that peer's record, and an acknowledgement of a packet settles the slot of the peer it came from only.
// Both peers have a packet of the same number in flight, so the acknowledgement of peer 1 would settle peer 0's slot if the records
// were shared.
void TestAnAckOfOnePeerDoesNotSettleTheSlotOfAnother() {
	outcomeCount.fill(0);
	Peers layer;
	layer.SetSession(0x1234);
	layer.OnLink(true, 0x1234);
	SentLog log;
	VUB::OutboxOf<VUB::AddressMeta> outbox(&log, &LogSend, nullptr, nullptr);

	std::array<uint8, 1> aPayload = {0xA1};
	std::array<uint8, 1> bPayload = {0xB2};
	std::array<uint8, 32> aOut{};
	std::array<uint8, 32> bOut{};
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(0), aPayload, aOut)) == ResultStatus::busy);
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(1), bPayload, bOut)) == ResultStatus::busy);
	layer.Process(0x1234, outbox);
	SIM_EXPECT(log.count == 2);
	SIM_EXPECT(log.packets[0].peer == 0);
	SIM_EXPECT(log.packets[1].peer == 1);
	SIM_EXPECT(log.packets[0].length == SyncBytes.size());
	SIM_EXPECT(log.packets[1].length == SyncBytes.size());
	for (std::size_t at = 0; at < SyncBytes.size(); ++at) {
		SIM_EXPECT(log.packets[0].bytes[at] == SyncBytes[at]);
		SIM_EXPECT(log.packets[1].bytes[at] == SyncBytes[at]);
	}

	SIM_EXPECT(StatusOf(layer.Take(MetaTo(0), std::span<const uint8>(SyncAck.data(), SyncAck.size()))) == ResultStatus::ok);
	SIM_EXPECT(StatusOf(layer.Take(MetaTo(1), std::span<const uint8>(SyncAck.data(), SyncAck.size()))) == ResultStatus::ok);

	std::array<uint8, 32> aSent{};
	std::array<uint8, 32> bSent{};
	Result<std::size_t> aResult = layer.Add(MetaTo(0), aPayload, aSent);
	Result<std::size_t> bResult = layer.Add(MetaTo(1), bPayload, bSent);
	SIM_EXPECT(aResult.IsOk());
	SIM_EXPECT(bResult.IsOk());
	SIM_EXPECT(aSent[0] == 0x01);
	SIM_EXPECT(aSent[2] == FirstDataNumberLow && aSent[3] == FirstDataNumberHigh);
	SIM_EXPECT(bSent[2] == FirstDataNumberLow && bSent[3] == FirstDataNumberHigh);

	// Peer 1 acknowledges its packet, which has the same number as peer 0's: only B is settled.
	std::array<uint8, 4> bAck = DataAck(bSent[1]);
	SIM_EXPECT(StatusOf(layer.Take(MetaTo(1), std::span<const uint8>(bAck.data(), bAck.size()))) == ResultStatus::ok);
	layer.Process(0x1235, outbox);
	SIM_EXPECT(outcomeCount[0xB2] == 1);
	SIM_EXPECT(outcomeStatus[0xB2] == ResultStatus::ok);
	SIM_EXPECT(outcomeCount[0xA1] == 0);

	// Peer 0's acknowledgement settles A.
	std::array<uint8, 4> aAck = DataAck(aSent[1]);
	SIM_EXPECT(StatusOf(layer.Take(MetaTo(0), std::span<const uint8>(aAck.data(), aAck.size()))) == ResultStatus::ok);
	layer.Process(0x1236, outbox);
	SIM_EXPECT(outcomeCount[0xA1] == 1);
	SIM_EXPECT(outcomeCount[0xB2] == 1);
}


// Two sessions are independent: peer 0 is established by its own sync, and a Send to peer 1 starts peer 1's session with a sync of its
// own, while the Send to peer 0 is accepted.
void TestPeersHaveIndependentSessions() {
	Peers layer;
	layer.SetSession(0x1234);
	layer.OnLink(true, 0x1234);
	SentLog log;
	VUB::OutboxOf<VUB::AddressMeta> outbox(&log, &LogSend, nullptr, nullptr);

	std::array<uint8, 1> payload = {0x00};
	std::array<uint8, 32> out{};
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(0), payload, out)) == ResultStatus::busy);
	layer.Process(0x1234, outbox);
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(log.packets[0].peer == 0);
	SIM_EXPECT(StatusOf(layer.Take(MetaTo(0), std::span<const uint8>(SyncAck.data(), SyncAck.size()))) == ResultStatus::ok);

	SIM_EXPECT(StatusOf(layer.Add(MetaTo(0), payload, out)) == ResultStatus::ok);
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(1), payload, out)) == ResultStatus::busy);
	log.count = 0;
	layer.Process(0x1235, outbox);
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(log.packets[0].peer == 1);
	SIM_EXPECT(log.packets[0].length == SyncBytes.size());
}


// An index past the peer count names no record: Add refuses it as an invalid parameter, and Take as invalid data.
void TestAnIndexPastThePeerCountIsRefused() {
	Peers layer;
	layer.SetSession(0x1234);
	layer.OnLink(true, 0x1234);
	std::array<uint8, 1> payload = {0x00};
	std::array<uint8, 32> out{};
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(2), payload, out)) == ResultStatus::invalidParameter);
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(255), payload, out)) == ResultStatus::invalidParameter);
	SIM_EXPECT(StatusOf(layer.Take(MetaTo(2), std::span<const uint8>(SyncAck.data(), SyncAck.size()))) == ResultStatus::invalidData);
}


// A broadcast packet has no record and no delivery: with the no-acknowledgement flag, a packet naming the no-peer index is passed through
// as an unsequenced packet, with its bytes after the one-byte header. The same packet without the flag names no record and is refused.
void TestABroadcastPacketPassesWithoutARecord() {
	Peers layer;
	std::array<uint8, 2> payload = {0x5A, 0x5B};
	std::array<uint8, 32> out{};

	VUB::AddressMeta meta = MetaTo(VUB::NoPeerIndex);
	meta.flags = VUB::Meta::NoAcknowledgeFlag;
	Result<std::size_t> added = layer.Add(meta, payload, out);
	SIM_EXPECT(added.IsOk());
	SIM_EXPECT(added.Value() == 3);
	SIM_EXPECT(out[0] == 0x00);
	SIM_EXPECT(out[1] == 0x5A);
	SIM_EXPECT(out[2] == 0x5B);

	SIM_EXPECT(StatusOf(layer.Add(MetaTo(VUB::NoPeerIndex), payload, out)) == ResultStatus::invalidParameter);
}


// A freed index settles the peer's open packet with noConnection, and nothing of the old peer is sent after it. A late acknowledgement of
// the old packet, on the same index, settles nothing: the record starts again with no session.
void TestAFreedPeerSettlesItsPacketAndSendsNothingMore() {
	outcomeCount.fill(0);
	Peers layer;
	layer.SetSession(0x1234);
	layer.OnLink(true, 0x1234);
	SentLog log;
	VUB::OutboxOf<VUB::AddressMeta> outbox(&log, &LogSend, nullptr, nullptr);

	std::array<uint8, 1> payload = {0xB2};
	std::array<uint8, 32> out{};
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(1), payload, out)) == ResultStatus::busy);
	layer.Process(0x1234, outbox);
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(log.packets[0].peer == 1);
	SIM_EXPECT(StatusOf(layer.Take(MetaTo(1), std::span<const uint8>(SyncAck.data(), SyncAck.size()))) == ResultStatus::ok);

	std::array<uint8, 32> sent{};
	Result<std::size_t> packet = layer.Add(MetaTo(1), payload, sent);
	SIM_EXPECT(packet.IsOk());
	std::array<uint8, 4> ack = DataAck(sent[1]);

	log.count = 0;
	layer.ResetPeer(1);
	layer.Process(0x1235, outbox);
	SIM_EXPECT(outcomeCount[0xB2] == 1);
	SIM_EXPECT(outcomeStatus[0xB2] == ResultStatus::noConnection);
	SIM_EXPECT(log.count == 0);

	SIM_EXPECT(StatusOf(layer.Take(MetaTo(1), std::span<const uint8>(ack.data(), ack.size()))) == ResultStatus::ok);
	layer.Process(0x1236, outbox);
	SIM_EXPECT(outcomeCount[0xB2] == 1);
	SIM_EXPECT(log.count == 0);
}


// The peer of each outcome, by the first byte of its payload.
inline std::array<uint8, 256> outcomePeerOf{};


void RecordOutcomePeer(const VUB::Outcome& outcome) {
	outcomePeerOf[outcome.payload[0]] = outcome.peer;
}


inline void (*const recordOutcomePeer)(const VUB::Outcome&) = &RecordOutcomePeer;


// The question whether a packet is still wanted, as the layer above answers it: the test keeps the peer it was asked about.
struct WantedSpy {
	static inline uint8 lastPeer = 0xFF;
	static inline std::size_t asked = 0;


	static bool Wanted(void*, uint8 peer, std::span<const uint8>) {
		lastPeer = peer;
		asked++;
		return true;
	}
};


// The restart handler of a layer above, with the peer of the restart.
struct RestartSpy {
	static void Restart(void*, uint8) {
	}
};


// A layer with two records that reports the outcome's peer and asks the layer above with the record's peer.
using PeerHooks = VUB::ReliableOf<40, 4, false, 2, VUB::ReliableOptions<40, 4>{
	.outcomeFn = &recordOutcomePeer,
	.restartOwnerFn = &VUB::RestartOwnerHandler<&RestartSpy::Restart>,
	.wantedFn = &VUB::WantedHandler<&WantedSpy::Wanted>}, VUB::AddressMeta>;


// An outcome names the peer of its record, and the question whether a resend is wanted names it too: a packet of peer 1 is asked about
// with peer 1, and the reset of the peer settles it with peer 1.
void TestTheOutcomeAndTheWantedQuestionNameThePeerOfTheRecord() {
	outcomePeerOf.fill(0xFF);
	WantedSpy::asked = 0;
	WantedSpy::lastPeer = 0xFF;
	PeerHooks layer;
	layer.SetSession(0x1234);
	layer.OnLink(true, 0x1234);
	SentLog log;
	VUB::OutboxOf<VUB::AddressMeta> outbox(&log, &LogSend, nullptr, nullptr);

	std::array<uint8, 1> payload = {0xB2};
	std::array<uint8, 32> out{};
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(1), payload, out)) == ResultStatus::busy);
	layer.Process(0x1234, outbox);
	SIM_EXPECT(StatusOf(layer.Take(MetaTo(1), std::span<const uint8>(SyncAck.data(), SyncAck.size()))) == ResultStatus::ok);

	layer.Process(0x1235, outbox);
	std::array<uint8, 32> sent{};
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(1), payload, sent)) == ResultStatus::ok);

	// The packet is due after its timeout: the layer above is asked about it with the peer of its record, and the resend goes to that peer.
	log.count = 0;
	layer.Process(0x1235 + 200001, outbox);
	SIM_EXPECT(WantedSpy::asked == 1);
	SIM_EXPECT(WantedSpy::lastPeer == 1);
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(log.packets[0].peer == 1);

	// The peer's record is reset: the packet is settled with noConnection and the outcome names peer 1.
	layer.ResetPeer(1);
	SIM_EXPECT(outcomePeerOf[0xB2] == 1);
}


// The link of each peer: the bit of the peer in testUpPeers.
inline uint8 testUpPeers = 0x01;


bool PeerLinkUp(void*, uint8 peer) {
	return ((testUpPeers >> peer) & 0x01) != 0;
}


// A record follows the link of its peer. While peer 1's link is down only peer 0 sends, and peer 1's sync goes out once its link is up.
void TestEachRecordFollowsTheLinkOfItsPeer() {
	testUpPeers = 0x01;
	Peers layer;
	layer.SetSession(0x1234);
	layer.OnLink(true, 0x1234);
	SentLog log;
	VUB::OutboxOf<VUB::AddressMeta> outbox(&log, &LogSend, nullptr, nullptr, nullptr, &PeerLinkUp);

	std::array<uint8, 1> payload = {0x00};
	std::array<uint8, 32> out{};
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(0), payload, out)) == ResultStatus::busy);
	SIM_EXPECT(StatusOf(layer.Add(MetaTo(1), payload, out)) == ResultStatus::busy);
	layer.Process(0x1234, outbox);
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(log.packets[0].peer == 0);

	testUpPeers = 0x03;
	layer.Process(0x1235, outbox);
	SIM_EXPECT(log.count == 2);
	SIM_EXPECT(log.packets[1].peer == 1);
	SIM_EXPECT(log.packets[1].length == SyncBytes.size());
}


int main() {
	TestAnAckOfOnePeerDoesNotSettleTheSlotOfAnother();
	TestPeersHaveIndependentSessions();
	TestAnIndexPastThePeerCountIsRefused();
	TestABroadcastPacketPassesWithoutARecord();
	TestAFreedPeerSettlesItsPacketAndSendsNothingMore();
	TestTheOutcomeAndTheWantedQuestionNameThePeerOfTheRecord();
	TestEachRecordFollowsTheLinkOfItsPeer();
	return SimFinish("TestVubReliablePeers");
}
