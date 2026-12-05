#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Outbox.h>
#include <Drivers/Interface/VUB/Requests.h>
#include <Drivers/Interface/VUB/Requests/Addressed.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The requests of a chain with an address block take a target. The stack's handle turns the target into a peer index through the block's
// IndexOf, and gives the index to the layer's handle. These tests stand a fake handle in for the layer's: it records the peer index of each
// call, so the conversion is checked alone. The block is a built-in table of four one-byte entries.

enum class PeerCommand : uint8 {
	start = 0x12,
	stop = 0x13,
	note = 0x14,
	hear = 0x15,
	yell = 0x16
};


enum class PeerStatus : uint8 {
	done = 0
};


using PeerCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<PeerCommand::start>()
			.Reply<PeerStatus>()
			.Cancellable()
			.ReplyTimeoutMs(5000)
			.TicketTimeoutMs(60000)
		.Command<PeerCommand::stop>()
			.Reply<PeerStatus>()
			.ReplyTimeoutMs(2000)
		.Command<PeerCommand::note>()
			.Fire()
		.Command<PeerCommand::hear>()
			.Reply<PeerStatus>()
			.Broadcastable()
			.Gathered()
			.ReplyTimeoutMs(5000)
			.TicketTimeoutMs(60000)
		.Command<PeerCommand::yell>()
			.Fire()
			.Broadcastable();
}>;


using Block = VUB::Address<1, 4, false, true>;
using Ref = VUB::PeerRef<1>;
using Node = VUB::Node<1>;


// What the fake handle records. The wrapper keeps a copy of the handle, so the handle points at a record that the test owns.
struct Record {
	uint8 lastPeer = 255;
	int sends = 0;
	int fires = 0;
	int cancels = 0;
	int everyoneSends = 0;
	int everyoneFires = 0;
	int pings = 0;
	int healths = 0;
};


// The fake handle: it writes the peer index of each call and the number of calls of each kind to its record.
class FakeHandle {
public:
	using CommandSet = PeerCommands;


	explicit FakeHandle(Record& target) : record(&target) {
	}


	template<auto Id, auto OnFinal, auto OnInterim = nullptr>
	Result<VUB::RequestId> Send(uint8 peer, const typename VUB::CommandOf<PeerCommands, Id>::BodyType&) const {
		record->lastPeer = peer;
		record->sends++;
		return VUB::RequestId{1};
	}


	template<auto Id, auto OnFinal, auto OnInterim = nullptr>
	Result<VUB::RequestId> SendEveryone(const typename VUB::CommandOf<PeerCommands, Id>::BodyType&) const {
		record->everyoneSends++;
		return VUB::RequestId{1};
	}


	template<auto Id>
	ResultStatus Fire(uint8 peer, const typename VUB::CommandOf<PeerCommands, Id>::BodyType&) const {
		record->lastPeer = peer;
		record->fires++;
		return ResultStatus::ok;
	}


	template<auto Id>
	ResultStatus FireEveryone(const typename VUB::CommandOf<PeerCommands, Id>::BodyType&) const {
		record->everyoneFires++;
		return ResultStatus::ok;
	}


	template<auto Handler>
	ResultStatus Ping(uint8 peer, uint16) const {
		record->lastPeer = peer;
		record->pings++;
		return ResultStatus::ok;
	}


	template<auto Handler>
	ResultStatus Health(uint8 peer) const {
		record->lastPeer = peer;
		record->healths++;
		return ResultStatus::ok;
	}


	template<auto Id>
	ResultStatus Cancel(uint8 peer, VUB::RequestId) const {
		record->lastPeer = peer;
		record->cancels++;
		return ResultStatus::ok;
	}


private:
	Record* record;
};


// A target names the entry of its address: the second node added is entry 1, and a send to its target reaches peer 1.
void TestTargetNamesItsPeer() {
	Block table;
	Result<Ref> first = table.Peers().Add(Node{{0x02}});
	Result<Ref> second = table.Peers().Add(Node{{0x03}});
	SIM_EXPECT(first.IsOk());
	SIM_EXPECT(second.IsOk());

	Record record;
	FakeHandle fake(record);
	VUB::AddressedRequests<FakeHandle, Block> requests(fake, table);
	const Result<VUB::RequestId> sent = requests.Send<PeerCommand::start, nullptr>(second.Value(), VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	SIM_EXPECT(record.sends == 1);
	SIM_EXPECT(record.lastPeer == 1);
}


// The index of a target is a hint: a reference whose hint names another entry still reaches the entry that holds its address.
void TestHintIsOnlyAHint() {
	Block table;
	SIM_EXPECT(table.Peers().Add(Node{{0x02}}).IsOk());
	SIM_EXPECT(table.Peers().Add(Node{{0x03}}).IsOk());

	Record record;
	FakeHandle fake(record);
	VUB::AddressedRequests<FakeHandle, Block> requests(fake, table);
	const Ref hinted{0, Node{{0x03}}};
	const Result<VUB::RequestId> sent = requests.Send<PeerCommand::start, nullptr>(hinted, VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	SIM_EXPECT(record.lastPeer == 1);
}


// A target to a node that was removed is refused as notFound, and the layer's handle is not called.
void TestRemovedTargetIsRefused() {
	Block table;
	Result<Ref> node = table.Peers().Add(Node{{0x02}});
	SIM_EXPECT(node.IsOk());
	const Ref target = node.Value();
	SIM_EXPECT(table.Peers().Forget(target) == ResultStatus::ok);

	Record record;
	FakeHandle fake(record);
	VUB::AddressedRequests<FakeHandle, Block> requests(fake, table);
	const Result<VUB::RequestId> sent = requests.Send<PeerCommand::start, nullptr>(target, VUB::NoBody{});
	SIM_EXPECT(sent.IsErr());
	SIM_EXPECT(sent.Error() == ResultStatus::notFound);
	SIM_EXPECT(record.sends == 0);
}


// A target to an address that was never added is refused as notFound, whatever its hint.
void TestUnknownTargetIsRefused() {
	Block table;
	SIM_EXPECT(table.Peers().Add(Node{{0x02}}).IsOk());

	Record record;
	FakeHandle fake(record);
	VUB::AddressedRequests<FakeHandle, Block> requests(fake, table);
	const Ref unknown{0, Node{{0x09}}};
	const Result<VUB::RequestId> sent = requests.Send<PeerCommand::start, nullptr>(unknown, VUB::NoBody{});
	SIM_EXPECT(sent.IsErr());
	SIM_EXPECT(sent.Error() == ResultStatus::notFound);
	SIM_EXPECT(record.sends == 0);
}


// A ping and a health request take the target's peer, like the other calls of the addressed handle.
void OnPingCall(ResultStatus, uint32) {
}


void OnHealthCall(const VUB::HealthReport<VUB::NoBody>&) {
}


void TestPingAndHealthNameTheirPeer() {
	Block table;
	SIM_EXPECT(table.Peers().Add(Node{{0x02}}).IsOk());
	Result<Ref> second = table.Peers().Add(Node{{0x03}});
	SIM_EXPECT(second.IsOk());

	Record record;
	FakeHandle fake(record);
	VUB::AddressedRequests<FakeHandle, Block> requests(fake, table);
	SIM_EXPECT(requests.template Ping<&OnPingCall>(second.Value(), 0) == ResultStatus::ok);
	SIM_EXPECT(record.pings == 1);
	SIM_EXPECT(record.lastPeer == 1);
	SIM_EXPECT(requests.template Health<&OnHealthCall>(second.Value()) == ResultStatus::ok);
	SIM_EXPECT(record.healths == 1);
	SIM_EXPECT(record.lastPeer == 1);
}


// The all-ones target is the broadcast: a Broadcastable() command reaches the layer's everyone form. A command that is not Broadcastable()
// is refused at the call, since the target is a run-time value.
void TestEveryoneTargetReachesTheEveryoneForm() {
	Block table;
	SIM_EXPECT(table.Peers().Add(Node{{0x02}}).IsOk());
	const Ref everyone = table.Peers().Everyone();

	Record record;
	FakeHandle fake(record);
	VUB::AddressedRequests<FakeHandle, Block> requests(fake, table);
	SIM_EXPECT((requests.Send<PeerCommand::hear, nullptr>(everyone, VUB::NoBody{}).IsOk()));
	SIM_EXPECT(record.everyoneSends == 1);
	SIM_EXPECT(record.sends == 0);

	SIM_EXPECT(requests.Fire<PeerCommand::yell>(everyone, VUB::NoBody{}) == ResultStatus::ok);
	SIM_EXPECT(record.everyoneFires == 1);
	SIM_EXPECT(record.fires == 0);

	const Result<VUB::RequestId> refusedSend = requests.Send<PeerCommand::start, nullptr>(everyone, VUB::NoBody{});
	SIM_EXPECT(refusedSend.IsErr());
	SIM_EXPECT(refusedSend.Error() == ResultStatus::notSupported);
	SIM_EXPECT(requests.Fire<PeerCommand::note>(everyone, VUB::NoBody{}) == ResultStatus::notSupported);
	SIM_EXPECT(record.sends == 0);
	SIM_EXPECT(record.fires == 0);
}


// Fire and Cancel take the target too: each names the entry of its target.
void TestFireAndCancelNameTheirPeer() {
	Block table;
	SIM_EXPECT(table.Peers().Add(Node{{0x02}}).IsOk());
	Result<Ref> second = table.Peers().Add(Node{{0x03}});
	SIM_EXPECT(second.IsOk());

	Record record;
	FakeHandle fake(record);
	VUB::AddressedRequests<FakeHandle, Block> requests(fake, table);
	SIM_EXPECT(requests.Fire<PeerCommand::note>(second.Value(), VUB::NoBody{}) == ResultStatus::ok);
	SIM_EXPECT(record.fires == 1);
	SIM_EXPECT(record.lastPeer == 1);

	SIM_EXPECT(requests.Cancel<PeerCommand::start>(second.Value(), VUB::RequestId{1}) == ResultStatus::ok);
	SIM_EXPECT(record.cancels == 1);
	SIM_EXPECT(record.lastPeer == 1);
}


// A removed target is refused by Fire and Cancel too, and the layer's handle is not called.
void TestFireAndCancelRefuseRemovedTarget() {
	Block table;
	Result<Ref> node = table.Peers().Add(Node{{0x02}});
	SIM_EXPECT(node.IsOk());
	const Ref target = node.Value();
	SIM_EXPECT(table.Peers().Forget(target) == ResultStatus::ok);

	Record record;
	FakeHandle fake(record);
	VUB::AddressedRequests<FakeHandle, Block> requests(fake, table);
	SIM_EXPECT(requests.Fire<PeerCommand::note>(target, VUB::NoBody{}) == ResultStatus::notFound);
	SIM_EXPECT(requests.Cancel<PeerCommand::start>(target, VUB::RequestId{1}) == ResultStatus::notFound);
	SIM_EXPECT(record.fires == 0);
	SIM_EXPECT(record.cancels == 0);
}


// The requests layer of a chain with an address block: its meta is an AddressMeta, so a request carries the peer it was sent to.
using PeerTable = VUB::RequestsOf<PeerCommands, VUB::Handlers<>, VUB::RequestsOptions{2, 0, 0, false}, VUB::AddressMeta>;


// The addressed layer keeps its state per peer, so it declares perPeer and has the ResetPeer that the builder requires (C-25). The same
// layer without an address block keeps no per-peer state and declares nothing.
static_assert(PeerTable::perPeer);
static_assert(!VUB::RequestsOf<PeerCommands, VUB::Handlers<>, VUB::RequestsOptions{2, 0, 0, false}, VUB::Meta>::perPeer);


// What the outbox records of each packet: the peer its meta names, and the packet's bytes.
struct PeerProbe {
	uint8 lastPeer = 255;
	std::size_t count = 0;
	std::array<uint8, 16> last{};
};


ResultStatus PeerProbeSend(void* owner, std::span<const uint8> packet, const VUB::AddressMeta& addressed) {
	PeerProbe* probe = static_cast<PeerProbe*>(owner);
	probe->lastPeer = addressed.peer;
	probe->count++;
	for (std::size_t index = 0; index < packet.size() && index < probe->last.size(); index++) {
		probe->last[index] = packet[index];
	}

	return ResultStatus::ok;
}


VUB::OutboxOf<VUB::AddressMeta> PeerProbeOutbox(PeerProbe& probe) {
	return VUB::OutboxOf<VUB::AddressMeta>(&probe, &PeerProbeSend, nullptr, nullptr);
}


inline std::size_t peerFinals = 0;


// A function that the handler of a final calls when a test sets it: the test's send from inside a handler.
inline void (*peerFinalHook)() = nullptr;


void OnPeerFinal(const VUB::Final<PeerStatus, VUB::NoBody>& reply) {
	(void)reply;
	peerFinals++;
	if (peerFinalHook != nullptr) {
		peerFinalHook();
	}
}


// A final that names the request's number and tag: the reply of the device, from the peer that the outbox recorded.
std::array<uint8, 6> PeerFinal(uint16 number, uint8 tag) {
	return {0x03, static_cast<uint8>(number & 0xFF), static_cast<uint8>(number >> 8), tag, 0x00, 0x00};
}


// The request names its peer on the wire: the meta of the packet carries the peer the handle was given.
void TestRequestCarriesItsPeer() {
	PeerTable layer;
	layer.SetSession(1);
	PeerProbe probe;
	PeerTable::Handle handle(layer, PeerProbeOutbox(probe));
	const uint8 peer = 1;
	const Result<VUB::RequestId> sent = handle.Send<PeerCommand::start, &OnPeerFinal>(peer, VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT(probe.lastPeer == 1);
}


// A final is taken by its peer: the final of peer 1 for the number of peer 1's request settles it, and the same bytes from peer 0 do not.
void TestFinalIsTakenByItsPeer() {
	PeerTable layer;
	layer.SetSession(1);
	PeerProbe probe;
	PeerTable::Handle handle(layer, PeerProbeOutbox(probe));
	const uint8 peer = 1;
	const Result<VUB::RequestId> sent = handle.Send<PeerCommand::start, &OnPeerFinal>(peer, VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	const uint16 number = static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
	const uint8 tag = probe.last[4];
	const std::array<uint8, 6> answer = PeerFinal(number, tag);
	peerFinals = 0;

	VUB::AddressMeta fromZero;
	fromZero.peer = 0;
	(void)layer.Take(fromZero, std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(peerFinals == 0);

	VUB::AddressMeta fromOne;
	fromOne.peer = 1;
	(void)layer.Take(fromOne, std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(peerFinals == 1);
}


// The queued requests of an addressed layer: a concurrent layer, so each request waits in the queue with its peer until Process sends it.
using QueuedPeerTable = VUB::RequestsOf<PeerCommands, VUB::Handlers<>, VUB::RequestsOptions{.open = 2, .concurrent = true}, VUB::AddressMeta>;


// What the outbox records of the queued packets: the peers the accepted packets went to, in order, and the last accepted packet. It refuses
// the packets to refusedPeer with noConnection, when refuses is set.
struct QueueProbe {
	std::array<uint8, 4> sentPeers{};
	std::size_t sent = 0;
	std::array<uint8, 8> last{};
	bool refuses = false;
	uint8 refusedPeer = 0;
};


ResultStatus QueueProbeSend(void* owner, std::span<const uint8> packet, const VUB::AddressMeta& addressed) {
	QueueProbe* probe = static_cast<QueueProbe*>(owner);
	if (probe->refuses && addressed.peer == probe->refusedPeer) {
		return ResultStatus::noConnection;
	}

	probe->sentPeers[probe->sent] = addressed.peer;
	probe->sent++;
	for (std::size_t index = 0; index < packet.size() && index < probe->last.size(); index++) {
		probe->last[index] = packet[index];
	}

	return ResultStatus::ok;
}


VUB::OutboxOf<VUB::AddressMeta> QueueProbeOutbox(QueueProbe& probe) {
	return VUB::OutboxOf<VUB::AddressMeta>(&probe, &QueueProbeSend, nullptr, nullptr);
}


// A queued request is not sent by its call: Process sends it, to the peer the call named.
void TestQueuedRequestGoesToItsPeer() {
	QueuedPeerTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	QueuedPeerTable::Handle handle(layer, QueueProbeOutbox(probe));
	const Result<VUB::RequestId> sent = handle.Send<PeerCommand::start, &OnPeerFinal>(1, VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	SIM_EXPECT(probe.sent == 0);
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 1);
	SIM_EXPECT(probe.sentPeers[0] == 1);
}


// Two queued requests keep their peers in the order they were queued.
void TestQueuedRequestsKeepTheirPeers() {
	QueuedPeerTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	QueuedPeerTable::Handle handle(layer, QueueProbeOutbox(probe));
	const Result<VUB::RequestId> first = handle.Send<PeerCommand::start, &OnPeerFinal>(1, VUB::NoBody{});
	const Result<VUB::RequestId> second = handle.Send<PeerCommand::start, &OnPeerFinal>(0, VUB::NoBody{});
	SIM_EXPECT(first.IsOk());
	SIM_EXPECT(second.IsOk());
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 2);
	SIM_EXPECT(probe.sentPeers[0] == 1);
	SIM_EXPECT(probe.sentPeers[1] == 0);
}


// A queued packet that the outbox refuses settles the request of its own peer, and only that one: the final of the other peer's request
// still settles that request.
void TestQueuedRefusalSettlesItsPeersRequest() {
	QueuedPeerTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	probe.refuses = true;
	probe.refusedPeer = 1;
	QueuedPeerTable::Handle handle(layer, QueueProbeOutbox(probe));
	const Result<VUB::RequestId> first = handle.Send<PeerCommand::start, &OnPeerFinal>(1, VUB::NoBody{});
	const Result<VUB::RequestId> second = handle.Send<PeerCommand::start, &OnPeerFinal>(0, VUB::NoBody{});
	SIM_EXPECT(first.IsOk());
	SIM_EXPECT(second.IsOk());
	peerFinals = 0;
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 1);
	SIM_EXPECT(peerFinals == 0);
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(peerFinals == 1);
	SIM_EXPECT(probe.sentPeers[0] == 0);

	const uint16 number = static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
	const uint8 tag = probe.last[4];
	const std::array<uint8, 6> answer = PeerFinal(number, tag);
	VUB::AddressMeta fromZero;
	fromZero.peer = 0;
	(void)layer.Take(fromZero, std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(peerFinals == 2);
}


// The handle of the concurrent test, and whether the send that the handler of a final made was accepted.
inline QueuedPeerTable::Handle* hookHandle = nullptr;
inline bool hookSentOk = false;


// The send to peer 0 that a handler makes. The handler runs after the take has left its section, so the send is made while the take is
// still in progress, after the request it closes was settled with its peer.
void SendToPeerZeroFromHandler() {
	hookSentOk = hookHandle->Send<PeerCommand::start, &OnPeerFinal>(0, VUB::NoBody{}).IsOk();
}


// The final of peer 1's request is taken, and the handler of that final sends to peer 0. The take settles peer 1's request with peer 1, so the
// send to peer 0 neither settles that request nor is settled by it: peer 0's request is open after the take, and only peer 0's final settles it.
void TestConcurrentFinalKeepsItsPeer() {
	QueuedPeerTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	QueuedPeerTable::Handle handle(layer, QueueProbeOutbox(probe));
	const Result<VUB::RequestId> first = handle.Send<PeerCommand::start, &OnPeerFinal>(1, VUB::NoBody{});
	SIM_EXPECT(first.IsOk());
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 1);
	const uint16 firstNumber = static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
	const uint8 firstTag = probe.last[4];
	const std::array<uint8, 6> firstAnswer = PeerFinal(firstNumber, firstTag);
	peerFinals = 0;

	hookHandle = &handle;
	hookSentOk = false;
	peerFinalHook = &SendToPeerZeroFromHandler;
	VUB::AddressMeta fromOne;
	fromOne.peer = 1;
	(void)layer.Take(fromOne, std::span<const uint8>(firstAnswer.data(), firstAnswer.size()));
	peerFinalHook = nullptr;
	hookHandle = nullptr;
	SIM_EXPECT(peerFinals == 1);
	SIM_EXPECT(hookSentOk);

	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 2);
	SIM_EXPECT(probe.sentPeers[1] == 0);
	const uint16 secondNumber = static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
	const uint8 secondTag = probe.last[4];
	const std::array<uint8, 6> secondAnswer = PeerFinal(secondNumber, secondTag);
	VUB::AddressMeta fromZero;
	fromZero.peer = 0;
	(void)layer.Take(fromOne, std::span<const uint8>(secondAnswer.data(), secondAnswer.size()));
	SIM_EXPECT(peerFinals == 1);
	(void)layer.Take(fromZero, std::span<const uint8>(secondAnswer.data(), secondAnswer.size()));
	SIM_EXPECT(peerFinals == 2);
}


// The handler of the freed-peer tests: how many finals it was called with, and the result of the last one.
inline std::size_t freedFinals = 0;
inline ResultStatus freedResult = ResultStatus::ok;


void OnFreedFinal(const VUB::Final<PeerStatus, VUB::NoBody>& reply) {
	freedFinals++;
	freedResult = reply.result;
}


// A request to peer A is open when the address block removes A and gives its index to peer B. The stack resets the index on the layer, so the
// request ends with noConnection, and B's final with A's number and tag does not settle anything.
void TestFreedPeerClosesItsRequest() {
	Block table;
	const Ref peerA = table.Peers().Add(Node{{0x02}}).Value();
	PeerTable layer;
	layer.SetSession(1);
	PeerProbe probe;
	PeerTable::Handle handle(layer, PeerProbeOutbox(probe));
	freedFinals = 0;
	freedResult = ResultStatus::ok;
	const Result<VUB::RequestId> sent = handle.Send<PeerCommand::start, &OnFreedFinal>(peerA.index, VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	const uint16 number = static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
	const std::array<uint8, 6> answer = PeerFinal(number, probe.last[4]);

	SIM_EXPECT(table.Peers().Forget(peerA) == ResultStatus::ok);
	layer.ResetPeer(peerA.index);
	layer.Process(0, PeerProbeOutbox(probe));
	SIM_EXPECT(freedFinals == 1);
	SIM_EXPECT(freedResult == ResultStatus::noConnection);

	const Ref peerB = table.Peers().Add(Node{{0x03}}).Value();
	SIM_EXPECT(peerB.index == peerA.index);
	VUB::AddressMeta fromB;
	fromB.peer = peerB.index;
	(void)layer.Take(fromB, std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(freedFinals == 1);
}


// A reset closes only the requests of the freed index: a request to the other peer stays open and is settled by its own final.
void TestFreedPeerLeavesOtherPeersOpen() {
	PeerTable layer;
	layer.SetSession(1);
	PeerProbe probe;
	PeerTable::Handle handle(layer, PeerProbeOutbox(probe));
	freedFinals = 0;
	freedResult = ResultStatus::ok;
	const Result<VUB::RequestId> first = handle.Send<PeerCommand::start, &OnFreedFinal>(1, VUB::NoBody{});
	const Result<VUB::RequestId> second = handle.Send<PeerCommand::start, &OnFreedFinal>(0, VUB::NoBody{});
	SIM_EXPECT(first.IsOk());
	SIM_EXPECT(second.IsOk());
	const uint16 keptNumber = static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
	const std::array<uint8, 6> keptAnswer = PeerFinal(keptNumber, probe.last[4]);

	layer.ResetPeer(1);
	layer.Process(0, PeerProbeOutbox(probe));
	SIM_EXPECT(freedFinals == 1);
	SIM_EXPECT(freedResult == ResultStatus::noConnection);

	VUB::AddressMeta fromZero;
	fromZero.peer = 0;
	(void)layer.Take(fromZero, std::span<const uint8>(keptAnswer.data(), keptAnswer.size()));
	SIM_EXPECT(freedFinals == 2);
	SIM_EXPECT(freedResult == ResultStatus::ok);
}


// The responder of a layer with an address block: a ticket is bound to the peer its request came from.
using PeerTicket = VUB::Ticket<PeerCommands, PeerCommand::start>;


inline std::array<PeerTicket, 2> serverTickets{};
inline std::size_t serverStarts = 0;
inline std::size_t serverCancels = 0;


void OnServerStart(PeerTicket ticket) {
	if (serverStarts < serverTickets.size()) {
		serverTickets[serverStarts] = ticket;
	}

	serverStarts++;
}


void OnServerCancel(PeerTicket ticket) {
	(void)ticket;
	serverCancels++;
}


using PeerServer = VUB::RequestsOf<PeerCommands, VUB::Handlers<VUB::On<PeerCommand::start, &OnServerStart>, VUB::OnCancel<PeerCommand::start, &OnServerCancel>>, VUB::RequestsOptions{.tickets = 2, .refusals = 2}, VUB::AddressMeta>;


// What the server's outbox records of each packet it sends: the peer its meta names, and the number and tag of the packet.
struct ServerProbe {
	std::size_t count = 0;
	std::array<uint8, 8> peers{};
	std::array<uint16, 8> numbers{};
	std::array<uint8, 8> tags{};
};


ResultStatus ServerProbeSend(void* owner, std::span<const uint8> packet, const VUB::AddressMeta& addressed) {
	ServerProbe* probe = static_cast<ServerProbe*>(owner);
	if (probe->count < probe->peers.size()) {
		probe->peers[probe->count] = addressed.peer;
		probe->numbers[probe->count] = static_cast<uint16>(packet[1] | (packet[2] << 8));
		probe->tags[probe->count] = packet[3];
	}

	probe->count++;
	return ResultStatus::ok;
}


VUB::OutboxOf<VUB::AddressMeta> ServerProbeOutbox(ServerProbe& probe) {
	return VUB::OutboxOf<VUB::AddressMeta>(&probe, &ServerProbeSend, nullptr, nullptr);
}


// A REQUEST of the start command with a number and a tag, and a CANCEL of the same request.
std::array<uint8, 5> StartRequest(uint16 number, uint8 tag) {
	return {0x01, static_cast<uint8>(PeerCommand::start), static_cast<uint8>(number & 0xFF), static_cast<uint8>(number >> 8), tag};
}


std::array<uint8, 4> CancelOf(uint16 number, uint8 tag) {
	return {0x05, static_cast<uint8>(number & 0xFF), static_cast<uint8>(number >> 8), tag};
}


// Two peers send a request with the same number and tag: each is its own ticket, and each final goes back to the peer it came from.
void TestResponderTicketsAreBoundToTheirPeer() {
	PeerServer server;
	server.SetSession(1);
	ServerProbe probe;
	serverStarts = 0;
	const std::array<uint8, 5> request = StartRequest(5, 1);
	VUB::AddressMeta fromZero;
	fromZero.peer = 0;
	VUB::AddressMeta fromOne;
	fromOne.peer = 1;
	(void)server.Take(fromZero, std::span<const uint8>(request.data(), request.size()));
	(void)server.Take(fromOne, std::span<const uint8>(request.data(), request.size()));
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(serverStarts == 2);

	SIM_EXPECT(serverTickets[1].Finish(PeerStatus::done) == ResultStatus::ok);
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT(probe.peers[0] == 1);
	SIM_EXPECT(probe.numbers[0] == 5);

	SIM_EXPECT(serverTickets[0].Finish(PeerStatus::done) == ResultStatus::ok);
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(probe.count == 2);
	SIM_EXPECT(probe.peers[1] == 0);
	SIM_EXPECT(probe.numbers[1] == 5);
}


// A CANCEL names the peer of its request: peer 1's CANCEL with peer 0's number and tag does not cancel peer 0's ticket, and peer 0's does.
void TestCancelNamesItsPeer() {
	PeerServer server;
	server.SetSession(1);
	ServerProbe probe;
	serverStarts = 0;
	serverCancels = 0;
	const std::array<uint8, 5> request = StartRequest(7, 2);
	VUB::AddressMeta fromZero;
	fromZero.peer = 0;
	VUB::AddressMeta fromOne;
	fromOne.peer = 1;
	(void)server.Take(fromZero, std::span<const uint8>(request.data(), request.size()));
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(serverStarts == 1);

	const std::array<uint8, 4> cancel = CancelOf(7, 2);
	(void)server.Take(fromOne, std::span<const uint8>(cancel.data(), cancel.size()));
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(serverCancels == 0);

	(void)server.Take(fromZero, std::span<const uint8>(cancel.data(), cancel.size()));
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(serverCancels == 1);
}


// A queued request to the freed peer is settled with noConnection, and Process sends nothing to that peer.
void TestResetSettlesQueuedRequestOfThePeer() {
	QueuedPeerTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	QueuedPeerTable::Handle handle(layer, QueueProbeOutbox(probe));
	freedFinals = 0;
	freedResult = ResultStatus::ok;
	const Result<VUB::RequestId> sent = handle.Send<PeerCommand::start, &OnFreedFinal>(1, VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	layer.ResetPeer(1);
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 0);
	SIM_EXPECT(freedFinals == 1);
	SIM_EXPECT(freedResult == ResultStatus::noConnection);
}


// A queued fire to the freed peer is dropped with the reset, and a queued fire to another peer is still sent.
void TestResetDropsQueuedFiresOfThePeer() {
	QueuedPeerTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	QueuedPeerTable::Handle handle(layer, QueueProbeOutbox(probe));
	SIM_EXPECT(handle.Fire<PeerCommand::note>(1, VUB::NoBody{}) == ResultStatus::ok);
	SIM_EXPECT(handle.Fire<PeerCommand::note>(0, VUB::NoBody{}) == ResultStatus::ok);
	layer.ResetPeer(1);
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 1);
	SIM_EXPECT(probe.sentPeers[0] == 0);
}


// A cancel queued to the peer is dropped with the reset: the request was sent before it, so the reset settles it with noConnection, and no
// CANCEL packet goes to the peer after the reset.
void TestResetDropsQueuedCancelOfThePeer() {
	QueuedPeerTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	QueuedPeerTable::Handle handle(layer, QueueProbeOutbox(probe));
	freedFinals = 0;
	freedResult = ResultStatus::ok;
	const Result<VUB::RequestId> sent = handle.Send<PeerCommand::start, &OnFreedFinal>(1, VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 1);
	SIM_EXPECT((handle.Cancel<PeerCommand::start>(1, sent.Value()) == ResultStatus::ok));
	layer.ResetPeer(1);
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 1);
	SIM_EXPECT(freedFinals == 1);
	SIM_EXPECT(freedResult == ResultStatus::noConnection);
}


// A fire queued to the peer before the reset is dropped, and a fire queued after it, to the peer that takes the index, is sent.
void TestResetDoesNotDropFiresQueuedAfterIt() {
	QueuedPeerTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	QueuedPeerTable::Handle handle(layer, QueueProbeOutbox(probe));
	SIM_EXPECT(handle.Fire<PeerCommand::note>(1, VUB::NoBody{}) == ResultStatus::ok);
	layer.ResetPeer(1);
	SIM_EXPECT(handle.Fire<PeerCommand::note>(1, VUB::NoBody{}) == ResultStatus::ok);
	layer.Process(0, QueueProbeOutbox(probe));
	SIM_EXPECT(probe.sent == 1);
	SIM_EXPECT(probe.sentPeers[0] == 1);
}


// A reset closes the tickets of the freed peer: a cancel from that peer finds no ticket, and the same number from the peer is a new request.
void TestResetClosesTicketsOfThePeer() {
	PeerServer server;
	server.SetSession(1);
	ServerProbe probe;
	serverStarts = 0;
	serverCancels = 0;
	const std::array<uint8, 5> request = StartRequest(7, 2);
	const std::array<uint8, 4> cancel = CancelOf(7, 2);
	VUB::AddressMeta fromOne;
	fromOne.peer = 1;
	(void)server.Take(fromOne, std::span<const uint8>(request.data(), request.size()));
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(serverStarts == 1);

	server.ResetPeer(1);
	(void)server.Take(fromOne, std::span<const uint8>(cancel.data(), cancel.size()));
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(serverCancels == 0);

	(void)server.Take(fromOne, std::span<const uint8>(request.data(), request.size()));
	server.Process(0, ServerProbeOutbox(probe));
	SIM_EXPECT(serverStarts == 2);
}


// The requests layer of an addressed chain with Reliable below: its outcomes come from Reliable, and the restart of a peer reaches it.
using OwnedPeerTable = VUB::RequestsOf<PeerCommands, VUB::Handlers<>, VUB::RequestsOptions{.open = 2, .ownerBelow = true}, VUB::AddressMeta>;


// The wanted question names the peer: a packet of peer 1's request is wanted for peer 1, and not for peer 0, which has no such request.
void TestDeliveryWantedNamesThePeer() {
	PeerTable layer;
	layer.SetSession(1);
	PeerProbe probe;
	PeerTable::Handle handle(layer, PeerProbeOutbox(probe));
	const Result<VUB::RequestId> sent = handle.Send<PeerCommand::start, &OnPeerFinal>(1, VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	const std::span<const uint8> packet(probe.last.data(), 5);
	SIM_EXPECT(PeerTable::DeliveryWanted(&layer, 1, packet));
	SIM_EXPECT(!PeerTable::DeliveryWanted(&layer, 0, packet));
}


// A restart of peer 1 closes the requests of peer 1 with reset, and leaves the request of peer 0 open: its final still settles it.
void TestRestartClosesOnlyThePeersRequests() {
	OwnedPeerTable layer;
	PeerProbe probe;
	OwnedPeerTable::Handle handle(layer, PeerProbeOutbox(probe));
	freedFinals = 0;
	freedResult = ResultStatus::ok;
	const Result<VUB::RequestId> first = handle.Send<PeerCommand::start, &OnFreedFinal>(1, VUB::NoBody{});
	const Result<VUB::RequestId> second = handle.Send<PeerCommand::start, &OnFreedFinal>(0, VUB::NoBody{});
	SIM_EXPECT(first.IsOk());
	SIM_EXPECT(second.IsOk());
	const uint16 keptNumber = static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
	const std::array<uint8, 6> keptAnswer = PeerFinal(keptNumber, probe.last[4]);

	OwnedPeerTable::DeliveryRestart(&layer, 1);
	layer.Process(0, PeerProbeOutbox(probe));
	SIM_EXPECT(freedFinals == 1);
	SIM_EXPECT(freedResult == ResultStatus::reset);

	VUB::AddressMeta fromZero;
	fromZero.peer = 0;
	(void)layer.Take(fromZero, std::span<const uint8>(keptAnswer.data(), keptAnswer.size()));
	SIM_EXPECT(freedFinals == 2);
	SIM_EXPECT(freedResult == ResultStatus::ok);
}


// The command of a link test: it fails while its link is down, so its send is refused when the link of its peer is down.
enum class LinkCommand : uint8 {
	start = 0x12
};


using LinkCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<LinkCommand::start>()
			.Reply<PeerStatus>()
			.ReplyTimeoutMs(5000)
			.FailWhileDown();
}>;


using LinkTable = VUB::RequestsOf<LinkCommands, VUB::Handlers<>, VUB::RequestsOptions{.open = 2, .concurrent = true}, VUB::AddressMeta>;


// The link of each peer: the bit of the peer in linkUpPeers.
inline uint8 linkUpPeers = 0x01;


bool PeerLinkBits(void*, uint8 peer) {
	return ((linkUpPeers >> peer) & 0x01) != 0;
}


// The link of peer 1 is down: a send to peer 1 is refused with noConnection, and a send to peer 0, whose link is up, is accepted.
void TestLinkDownOfOnePeerRefusesOnlyItsRequests() {
	linkUpPeers = 0x01;
	LinkTable layer;
	layer.SetSession(1);
	QueueProbe probe;
	VUB::OutboxOf<VUB::AddressMeta> outbox(&probe, &QueueProbeSend, nullptr, nullptr, nullptr, &PeerLinkBits);
	LinkTable::Handle handle(layer, outbox);
	const Result<VUB::RequestId> refused = handle.Send<LinkCommand::start, &OnPeerFinal>(1, VUB::NoBody{});
	SIM_EXPECT(refused.IsErr());
	SIM_EXPECT(refused.Error() == ResultStatus::noConnection);
	const Result<VUB::RequestId> accepted = handle.Send<LinkCommand::start, &OnPeerFinal>(0, VUB::NoBody{});
	SIM_EXPECT(accepted.IsOk());
	layer.Process(0, outbox);
	SIM_EXPECT(probe.sent == 1);
	SIM_EXPECT(probe.sentPeers[0] == 0);
}


int main() {
	TestDeliveryWantedNamesThePeer();
	TestRestartClosesOnlyThePeersRequests();
	TestLinkDownOfOnePeerRefusesOnlyItsRequests();
	TestResponderTicketsAreBoundToTheirPeer();
	TestCancelNamesItsPeer();
	TestResetSettlesQueuedRequestOfThePeer();
	TestResetDropsQueuedFiresOfThePeer();
	TestResetDropsQueuedCancelOfThePeer();
	TestResetDoesNotDropFiresQueuedAfterIt();
	TestResetClosesTicketsOfThePeer();
	TestFreedPeerClosesItsRequest();
	TestFreedPeerLeavesOtherPeersOpen();
	TestConcurrentFinalKeepsItsPeer();
	TestQueuedRequestGoesToItsPeer();
	TestQueuedRequestsKeepTheirPeers();
	TestQueuedRefusalSettlesItsPeersRequest();
	TestRequestCarriesItsPeer();
	TestFinalIsTakenByItsPeer();
	TestTargetNamesItsPeer();
	TestHintIsOnlyAHint();
	TestRemovedTargetIsRefused();
	TestUnknownTargetIsRefused();
	TestEveryoneTargetReachesTheEveryoneForm();
	TestPingAndHealthNameTheirPeer();
	TestFireAndCancelNameTheirPeer();
	TestFireAndCancelRefuseRemovedTarget();
	return SimFinish("TestVubRequestsPeers");
}
