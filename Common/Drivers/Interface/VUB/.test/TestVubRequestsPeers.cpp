#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Requests.h>
#include <Drivers/Interface/VUB/Requests/Addressed.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>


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


int main() {
	TestTargetNamesItsPeer();
	TestHintIsOnlyAHint();
	TestRemovedTargetIsRefused();
	TestUnknownTargetIsRefused();
	TestFireAndCancelNameTheirPeer();
	TestFireAndCancelRefuseRemovedTarget();
	return SimFinish("TestVubRequestsPeers");
}
