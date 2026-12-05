#include "Chains.h"
#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Outbox.h>
#include <Drivers/Interface/VUB/Requests.h>
#include <Drivers/Interface/VUB/Requests/Addressed.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


// Replies to a broadcast request, gathered (design 6.2). A requester opens one slot for a command that is Broadcastable() and Gathered();
// the slot takes one final from each answering node and stays open until its deadline, when the handler gets a closing call. The handler
// reads the answering node's peer from the final. A responder delays its replies by reply slot, so the answers to several requests do not
// all go out at once. The replies to a broadcast carry NoAcknowledgeFlag. The expectations are the wire shapes of section 3.3 and the
// rules of 6.2.


enum class GatherCommand : uint8 {
	ask = 0x12,
	few = 0x13,
	note = 0x14,
	plain = 0x15
};


enum class GatherStatus : uint8 {
	done = 0
};


// The command set of the tests: ask and few are broadcast commands with a reply, so they are Gathered(); note is a broadcast command with
// no reply, sent with Fire; plain is an ordinary command with a reply.
using GatherCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<GatherCommand::ask>()
			.Reply<GatherStatus>()
			.Broadcastable()
			.Gathered()
			.ReplyTimeoutMs(50)
			.TicketTimeoutMs(5000)
		.Command<GatherCommand::few>()
			.Reply<GatherStatus>()
			.Broadcastable()
			.Gathered()
			.ReplyTimeoutMs(50)
			.TicketTimeoutMs(5000)
		.Command<GatherCommand::note>()
			.Fire()
			.Broadcastable()
		.Command<GatherCommand::plain>()
			.Reply<GatherStatus>()
			.ReplyTimeoutMs(5000)
			.TicketTimeoutMs(5000);
}>;


static_assert(VUB::CommandInfoOf<GatherCommands, GatherCommand::ask>().gathered);
static_assert(VUB::CommandInfoOf<GatherCommands, GatherCommand::ask>().broadcastable);
static_assert(!VUB::CommandInfoOf<GatherCommands, GatherCommand::plain>().gathered);


// The final handler records each call: the result, the answering peer, and how many times it ran.
inline std::size_t gatheredFinals = 0;
inline std::array<ResultStatus, 8> gatheredResult{};
inline std::array<uint8, 8> gatheredFrom{};


void OnGatheredFinal(const VUB::Final<GatherStatus, VUB::NoBody>& reply) {
	if (gatheredFinals < gatheredResult.size()) {
		gatheredResult[gatheredFinals] = reply.result;
		gatheredFrom[gatheredFinals] = reply.From();
	}

	gatheredFinals++;
}


// What the requester's outbox records: the meta of each packet and its bytes.
struct GatherProbe {
	std::size_t count = 0;
	std::array<uint8, 4> peers{};
	std::array<uint8, 4> flags{};
	std::array<VUB::Reach, 4> reaches{};
	std::array<uint8, 32> last{};
	std::size_t lastLength = 0;
};


ResultStatus GatherProbeSend(void* owner, std::span<const uint8> packet, const VUB::AddressMeta& meta) {
	GatherProbe* probe = static_cast<GatherProbe*>(owner);
	if (probe->count < probe->peers.size()) {
		probe->peers[probe->count] = meta.peer;
		probe->flags[probe->count] = meta.flags;
		probe->reaches[probe->count] = meta.reach;
	}

	probe->lastLength = packet.size();
	for (std::size_t index = 0; index < packet.size() && index < probe->last.size(); index++) {
		probe->last[index] = packet[index];
	}

	probe->count++;
	return ResultStatus::ok;
}


VUB::OutboxOf<VUB::AddressMeta> GatherProbeOutbox(GatherProbe& probe) {
	return VUB::OutboxOf<VUB::AddressMeta>(&probe, &GatherProbeSend, nullptr, nullptr);
}


// The requester of the tests: two slots, a gather in each, and the late replies counted.
using GatherRequester = VUB::RequestsOf<GatherCommands, VUB::Handlers<>, VUB::RequestsOptions{.open = 2, .counted = true}, VUB::AddressMeta>;


// The number and tag of the request the probe last recorded: a REQUEST is 01 id number(2) tag body.
uint16 ProbeNumber(const GatherProbe& probe) {
	return static_cast<uint16>(probe.last[2] | (probe.last[3] << 8));
}


uint8 ProbeTag(const GatherProbe& probe) {
	return probe.last[4];
}


// A FINAL with code ok and status done for a request number and tag.
std::array<uint8, 6> GatherFinal(uint16 number, uint8 tag) {
	return {0x03, static_cast<uint8>(number & 0xFF), static_cast<uint8>(number >> 8), tag, 0x00, 0x00};
}


VUB::AddressMeta FromPeer(uint8 peer) {
	VUB::AddressMeta meta;
	meta.peer = peer;
	return meta;
}


void ResetGatherState() {
	gatheredFinals = 0;
	gatheredResult.fill(ResultStatus::ok);
	gatheredFrom.fill(255);
}


// A broadcast request is sent with the everyone reach, no peer, and the no-acknowledgement flag (design 6.1, 6.2).
void TestBroadcastRequestNamesEveryone() {
	ResetGatherState();
	GatherRequester layer;
	layer.SetSession(1);
	GatherProbe probe;
	GatherRequester::Handle handle(layer, GatherProbeOutbox(probe));
	const Result<VUB::RequestId> sent = handle.template SendEveryone<GatherCommand::ask, &OnGatheredFinal>(VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT(probe.reaches[0] == VUB::Reach::everyone);
	SIM_EXPECT(probe.peers[0] == 255);
	SIM_EXPECT((probe.flags[0] & VUB::Meta::NoAcknowledgeFlag) != 0);
	SIM_EXPECT(probe.last[0] == VUB::RequestWire::KindRequest);
	SIM_EXPECT(probe.last[1] == static_cast<uint8>(GatherCommand::ask));
}


// A gathered slot takes one final from each answering node: the handler runs once per final with the answering peer, and the slot stays
// open until its deadline. At the deadline it gets a closing call: the timeout result, and no peer.
void TestGatheredSlotTakesFinalsFromEachPeer() {
	ResetGatherState();
	testNowUs = 0;
	GatherRequester layer;
	layer.SetSession(1);
	GatherProbe probe;
	GatherRequester::Handle handle(layer, GatherProbeOutbox(probe));
	SIM_EXPECT((handle.template SendEveryone<GatherCommand::ask, &OnGatheredFinal>(VUB::NoBody{}).IsOk()));
	const uint16 number = ProbeNumber(probe);
	const uint8 tag = ProbeTag(probe);
	layer.Process(0, GatherProbeOutbox(probe));

	const std::array<uint8, 6> answer = GatherFinal(number, tag);
	(void)layer.Take(FromPeer(1), std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(gatheredFinals == 1);
	SIM_EXPECT(gatheredFrom[0] == 1);
	SIM_EXPECT(gatheredResult[0] == ResultStatus::ok);

	// A second node answers the same request: the slot is still open, and the final names the second peer.
	(void)layer.Take(FromPeer(2), std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(gatheredFinals == 2);
	SIM_EXPECT(gatheredFrom[1] == 2);
	SIM_EXPECT(gatheredResult[1] == ResultStatus::ok);

	// Before the deadline there is no closing call.
	testNowUs = 49999;
	layer.Process(49999, GatherProbeOutbox(probe));
	SIM_EXPECT(gatheredFinals == 2);

	// At the deadline the handler gets its closing call: timeout, and no answering node.
	testNowUs = 50000;
	layer.Process(50000, GatherProbeOutbox(probe));
	SIM_EXPECT(gatheredFinals == 3);
	SIM_EXPECT(gatheredResult[2] == ResultStatus::timeout);
	SIM_EXPECT(gatheredFrom[2] == 255);

	// The slot is closed: a final after the deadline runs no handler, and a counted layer counts the late reply.
	(void)layer.Take(FromPeer(1), std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(gatheredFinals == 3);
	SIM_EXPECT(layer.LateReplies() == 1);
}


// A final of a gathered command from another peer is taken by the request's number and tag alone. A final of an ordinary command from the
// wrong peer is not taken: the peer is part of the match there.
void TestPeerMatchOfFinals() {
	ResetGatherState();
	testNowUs = 0;
	GatherRequester layer;
	layer.SetSession(1);
	GatherProbe probe;
	GatherRequester::Handle handle(layer, GatherProbeOutbox(probe));
	SIM_EXPECT((handle.template Send<GatherCommand::plain, &OnGatheredFinal>(0, VUB::NoBody{}).IsOk()));
	const uint16 number = ProbeNumber(probe);
	const uint8 tag = ProbeTag(probe);
	layer.Process(0, GatherProbeOutbox(probe));
	const std::array<uint8, 6> answer = GatherFinal(number, tag);

	(void)layer.Take(FromPeer(1), std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(gatheredFinals == 0);
	(void)layer.Take(FromPeer(0), std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(gatheredFinals == 1);
	SIM_EXPECT(gatheredFrom[0] == 0);
}


// A request that ends locally, here at its deadline, names no answering node: the final has the timeout result and no peer. The same
// rule as the closing call of a gathered request.
void TestLocalEndNamesNoPeer() {
	ResetGatherState();
	testNowUs = 0;
	GatherRequester layer;
	layer.SetSession(1);
	GatherProbe probe;
	GatherRequester::Handle handle(layer, GatherProbeOutbox(probe));
	SIM_EXPECT((handle.template Send<GatherCommand::plain, &OnGatheredFinal>(0, VUB::NoBody{}).IsOk()));
	layer.Process(0, GatherProbeOutbox(probe));

	// The plain command gives up after 5000 ms, with no final from the peer.
	testNowUs = 5000000;
	layer.Process(5000000, GatherProbeOutbox(probe));
	SIM_EXPECT(gatheredFinals == 1);
	SIM_EXPECT(gatheredResult[0] == ResultStatus::timeout);
	SIM_EXPECT(gatheredFrom[0] == 255);
}


// A gathered slot takes a final only from a peer the requester knows: a final from the no-peer index (a source not in the address
// block's table) is a late reply, and the handler does not run for it.
void TestGatheredFinalFromUnknownPeerIsLate() {
	ResetGatherState();
	testNowUs = 0;
	GatherRequester layer;
	layer.SetSession(1);
	GatherProbe probe;
	GatherRequester::Handle handle(layer, GatherProbeOutbox(probe));
	SIM_EXPECT((handle.template SendEveryone<GatherCommand::ask, &OnGatheredFinal>(VUB::NoBody{}).IsOk()));
	const uint16 number = ProbeNumber(probe);
	const uint8 tag = ProbeTag(probe);
	layer.Process(0, GatherProbeOutbox(probe));
	const std::array<uint8, 6> answer = GatherFinal(number, tag);
	(void)layer.Take(FromPeer(255), std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(gatheredFinals == 0);
	(void)layer.Take(FromPeer(1), std::span<const uint8>(answer.data(), answer.size()));
	SIM_EXPECT(gatheredFinals == 1);
	SIM_EXPECT(gatheredFrom[0] == 1);
}


// What the responder's outbox records: the meta of each packet, and the number and kind of the packet.
struct ReplyProbe {
	std::size_t count = 0;
	std::array<uint8, 8> peers{};
	std::array<uint8, 8> flags{};
	std::array<uint16, 8> numbers{};
};


ResultStatus ReplyProbeSend(void* owner, std::span<const uint8> packet, const VUB::AddressMeta& meta) {
	ReplyProbe* probe = static_cast<ReplyProbe*>(owner);
	if (probe->count < probe->peers.size()) {
		probe->peers[probe->count] = meta.peer;
		probe->flags[probe->count] = meta.flags;
		probe->numbers[probe->count] = packet.size() >= 3 ? static_cast<uint16>(packet[1] | (packet[2] << 8)) : 0;
	}

	probe->count++;
	return ResultStatus::ok;
}


VUB::OutboxOf<VUB::AddressMeta> ReplyProbeOutbox(ReplyProbe& probe) {
	return VUB::OutboxOf<VUB::AddressMeta>(&probe, &ReplyProbeSend, nullptr, nullptr);
}


using AskTicket = VUB::Ticket<GatherCommands, GatherCommand::ask>;


inline std::size_t servedRequests = 0;
inline std::array<AskTicket, 4> servedTickets{};


void OnAskTicket(AskTicket ticket) {
	if (servedRequests < servedTickets.size()) {
		servedTickets[servedRequests] = ticket;
	}

	servedRequests++;
	(void)ticket.Finish(GatherStatus::done);
}


// The responder of the tests: two tickets, two reply slots of 1000 us each.
using GatherResponder = VUB::RequestsOf<GatherCommands, VUB::Handlers<VUB::On<GatherCommand::ask, &OnAskTicket>>,
	VUB::RequestsOptions{.tickets = 2, .replySlots = 2, .replySlotUs = 1000}, VUB::AddressMeta>;


// A REQUEST of the ask command with a number and a tag.
std::array<uint8, 5> AskRequest(uint16 number, uint8 tag) {
	return {0x01, static_cast<uint8>(GatherCommand::ask), static_cast<uint8>(number & 0xFF), static_cast<uint8>(number >> 8), tag};
}


// A broadcast request reaches the responder with the everyone reach. Its two replies go out one reply slot apart: the first at the moment
// of its Process, the second 1000 us later, and the reply to a broadcast carries NoAcknowledgeFlag.
void TestDelayedRepliesFollowTheirSlots() {
	servedRequests = 0;
	GatherResponder server;
	server.SetSession(1);
	ReplyProbe probe;
	VUB::AddressMeta everyone;
	everyone.peer = 0;
	everyone.reach = VUB::Reach::everyone;
	const std::array<uint8, 5> first = AskRequest(5, 1);
	const std::array<uint8, 5> second = AskRequest(6, 2);
	(void)server.Take(everyone, std::span<const uint8>(first.data(), first.size()));
	(void)server.Take(everyone, std::span<const uint8>(second.data(), second.size()));

	// The handlers run at this Process and finish both tickets. The first slot answers at once, the second one slot later.
	server.Process(1000, ReplyProbeOutbox(probe));
	SIM_EXPECT(servedRequests == 2);
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT(probe.numbers[0] == 5);
	SIM_EXPECT((probe.flags[0] & VUB::Meta::NoAcknowledgeFlag) != 0);

	server.Process(1999, ReplyProbeOutbox(probe));
	SIM_EXPECT(probe.count == 1);
	server.Process(2000, ReplyProbeOutbox(probe));
	SIM_EXPECT(probe.count == 2);
	SIM_EXPECT(probe.numbers[1] == 6);
	SIM_EXPECT((probe.flags[1] & VUB::Meta::NoAcknowledgeFlag) != 0);
}


// A reply to a unicast request has no no-acknowledgement flag: the request was acknowledged end to end like any other.
void TestUnicastReplyIsAcknowledged() {
	servedRequests = 0;
	GatherResponder server;
	server.SetSession(1);
	ReplyProbe probe;
	VUB::AddressMeta own;
	own.peer = 0;
	const std::array<uint8, 5> request = AskRequest(7, 3);
	(void)server.Take(own, std::span<const uint8>(request.data(), request.size()));
	server.Process(0, ReplyProbeOutbox(probe));
	SIM_EXPECT(servedRequests == 1);
	SIM_EXPECT(probe.count == 1);
	SIM_EXPECT((probe.flags[0] & VUB::Meta::NoAcknowledgeFlag) == 0);
}


// The gathered reply of a stack: a requester with two ports and two responder nodes, one on each port. A broadcast request goes out on both
// ports, each node answers, and the requester's handler runs once per node and then a closing call at the deadline.
inline std::size_t starReplies = 0;
inline std::array<uint8, 4> starFrom{};
inline std::array<ResultStatus, 4> starResults{};


void OnStarFinal(const VUB::Final<GatherStatus, VUB::NoBody>& reply) {
	if (starReplies < starFrom.size()) {
		starFrom[starReplies] = reply.From();
		starResults[starReplies] = reply.result;
	}

	starReplies++;
}


inline std::size_t starServed = 0;
inline std::size_t starReceived = 0;


void StarReceive(const VUB::AddressMeta&, std::span<const uint8>) {
	starReceived++;
}


void OnStarRequest(AskTicket ticket) {
	starServed++;
	(void)ticket.Finish(GatherStatus::done);
}


using StarRequester = VUB::RequestsOf<GatherCommands, VUB::Handlers<>, VUB::RequestsOptions{}, VUB::AddressMeta>;
using StarResponder = VUB::RequestsOf<GatherCommands, VUB::Handlers<VUB::On<GatherCommand::ask, &OnStarRequest>>,
	VUB::RequestsOptions{}, VUB::AddressMeta>;
using StarRequesterStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<StarRequester>().Open(2)
		.Address<VUB::Address<1, 4, true, true>>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.MaxPayload(16)
		.OnReceive<&StarReceive>()
		.Clock<&TestClock>();
}>;
using StarResponderStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<StarResponder>().Tickets(2)
		.Address<VUB::Address<1, 4, true, true>>()
		.Link<PacketEnd>()
		.MaxPayload(16)
		.OnReceive<&StarReceive>()
		.Clock<&TestClock>();
}>;


template<typename StackType, std::size_t Port>
struct StarFeed {
	StackType& stack;


	void FeedPacket(std::span<const uint8> packet) {
		stack.template FeedPacket<Port>(packet);
	}
};


struct NoteFeed {
	StarResponderStack& stack;


	void FeedPacket(std::span<const uint8> packet) {
		stack.FeedPacket(packet);
	}
};


void TestGatheredRepliesOnAStar() {
	ResetTestState();
	starReplies = 0;
	starServed = 0;
	starReceived = 0;
	PacketLine first(VUB::Faults{});
	PacketLine second(VUB::Faults{});
	StarRequesterStack requester(first.a, second.a);
	StarResponderStack nodeOne(first.b);
	StarResponderStack nodeTwo(second.b);
	SIM_EXPECT(requester.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(nodeOne.SetAddress(VUB::Node<1>{{0x02}}) == ResultStatus::ok);
	SIM_EXPECT(nodeTwo.SetAddress(VUB::Node<1>{{0x03}}) == ResultStatus::ok);
	SIM_EXPECT(requester.Peers().Add(VUB::Node<1>{{0x02}}).IsOk());
	SIM_EXPECT(requester.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());
	SIM_EXPECT(nodeOne.Peers().Add(VUB::Node<1>{{0x01}}).IsOk());
	SIM_EXPECT(nodeTwo.Peers().Add(VUB::Node<1>{{0x01}}).IsOk());

	testNowUs = 1000;
	requester.Requests().SetSession(1);
	const Result<VUB::RequestId> sent = requester.Requests().template SendEveryone<GatherCommand::ask, &OnStarFinal>(VUB::NoBody{});
	SIM_EXPECT(sent.IsOk());
	requester.Process();

	// The request goes out on both ports. Each node hears it.
	StarFeed<StarRequesterStack, 0> backToPortZero{requester};
	StarFeed<StarRequesterStack, 1> backToPortOne{requester};
	NoteFeed toNodeOne{nodeOne};
	NoteFeed toNodeTwo{nodeTwo};
	first.DeliverToB(toNodeOne);
	second.DeliverToB(toNodeTwo);
	first.DeliverToA(backToPortZero);
	second.DeliverToA(backToPortOne);
	nodeOne.Process();
	nodeTwo.Process();
	SIM_EXPECT(starServed == 2);

	// Both nodes answer. The requester takes each final: one per node, named by the peer of the node in the requester's table.
	first.DeliverToA(backToPortZero);
	second.DeliverToA(backToPortOne);
	requester.Process();
	SIM_EXPECT(starReplies == 2);
	SIM_EXPECT(starFrom[0] == 0);
	SIM_EXPECT(starResults[0] == ResultStatus::ok);
	SIM_EXPECT(starFrom[1] == 1);
	SIM_EXPECT(starResults[1] == ResultStatus::ok);

	// The deadline gives the closing call.
	testNowUs = 51000;
	requester.Process();
	SIM_EXPECT(starReplies == 3);
	SIM_EXPECT(starFrom[2] == 255);
	SIM_EXPECT(starResults[2] == ResultStatus::timeout);
}


int main() {
	TestBroadcastRequestNamesEveryone();
	TestGatheredSlotTakesFinalsFromEachPeer();
	TestPeerMatchOfFinals();
	TestGatheredFinalFromUnknownPeerIsLate();
	TestLocalEndNamesNoPeer();
	TestDelayedRepliesFollowTheirSlots();
	TestUnicastReplyIsAcknowledged();
	TestGatheredRepliesOnAStar();
	return SimFinish("TestVubGathered");
}
