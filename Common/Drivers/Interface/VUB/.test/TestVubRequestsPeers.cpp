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
	note = 0x14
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
		.Command<PeerCommand::stop>()
			.Reply<PeerStatus>()
			.ReplyTimeoutMs(2000)
		.Command<PeerCommand::note>()
			.Fire();
}>;


using Block = VUB::Address<1, 4>;
using Ref = VUB::PeerRef<1>;
using Node = VUB::Node<1>;


// What the fake handle records. The wrapper keeps a copy of the handle, so the handle points at a record that the test owns.
struct Record {
	uint8 lastPeer = 255;
	int sends = 0;
	int fires = 0;
	int cancels = 0;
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


	template<auto Id>
	ResultStatus Fire(uint8 peer, const typename VUB::CommandOf<PeerCommands, Id>::BodyType&) const {
		record->lastPeer = peer;
		record->fires++;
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


// What the outbox records of each packet: the peer its meta names, and the packet's bytes.
struct PeerProbe {
	uint8 lastPeer = 255;
	std::size_t count = 0;
	std::array<uint8, 16> last{};
};


ResultStatus PeerProbeSend(void* owner, std::span<const uint8> packet, const VUB::Meta& meta) {
	PeerProbe* probe = static_cast<PeerProbe*>(owner);
	const VUB::AddressMeta& addressed = static_cast<const VUB::AddressMeta&>(meta);
	probe->lastPeer = addressed.peer;
	probe->count++;
	for (std::size_t index = 0; index < packet.size() && index < probe->last.size(); index++) {
		probe->last[index] = packet[index];
	}

	return ResultStatus::ok;
}


VUB::Outbox PeerProbeOutbox(PeerProbe& probe) {
	return VUB::Outbox(&probe, &PeerProbeSend, nullptr, nullptr);
}


inline std::size_t peerFinals = 0;


void OnPeerFinal(const VUB::Final<PeerStatus, VUB::NoBody>& reply) {
	(void)reply;
	peerFinals++;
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


int main() {
	TestRequestCarriesItsPeer();
	TestFinalIsTakenByItsPeer();
	TestTargetNamesItsPeer();
	TestHintIsOnlyAHint();
	TestRemovedTargetIsRefused();
	TestUnknownTargetIsRefused();
	TestFireAndCancelNameTheirPeer();
	TestFireAndCancelRefuseRemovedTarget();
	return SimFinish("TestVubRequestsPeers");
}
