#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>


// Two entries, one address byte, no options: a Target is a PeerRef, an index and a generation that Remove and Expire bump.
using Table = VUB::Address<1, 2>;

// Four entries that expire after 60 seconds of silence.
using Idle = VUB::Address<1, 4, false, false, false, false, 0, 60000>;


// A PeerRef kept across a Remove and a re-Add of another node is refused with notFound: the freed index is taken by a new node, and the
// old reference names the generation that was freed.
void TestStaleRefAfterRemoveAndReAddIsRefused() {
	Table table;
	Result<VUB::PeerRef> first = table.Table().Add(VUB::Node<1>{{0x0A}});
	SIM_EXPECT(first.IsOk());
	Result<VUB::PeerRef> second = table.Table().Add(VUB::Node<1>{{0x0B}});
	SIM_EXPECT(second.IsOk());

	const VUB::PeerRef kept = first.Value();
	SIM_EXPECT(kept.index == 0);
	SIM_EXPECT(table.Table().Forget(kept) == ResultStatus::ok);

	Result<VUB::PeerRef> third = table.Table().Add(VUB::Node<1>{{0x0C}});
	SIM_EXPECT(third.IsOk());
	SIM_EXPECT(third.Value().index == 0);
	SIM_EXPECT(third.Value().generation != kept.generation);

	SIM_EXPECT(table.IndexOf(kept).Error() == ResultStatus::notFound);
	SIM_EXPECT(table.Table().Forget(kept) == ResultStatus::notFound);
	SIM_EXPECT(table.IndexOf(third.Value()).Value() == 0);
}


// A live reference resolves to its index, and Forget of a live reference frees the entry.
void TestLiveRefResolvesAndForgets() {
	Table table;
	Result<VUB::PeerRef> added = table.Table().Add(VUB::Node<1>{{0x0A}});
	SIM_EXPECT(added.IsOk());
	const VUB::PeerRef ref = added.Value();

	SIM_EXPECT(table.IndexOf(ref).IsOk());
	SIM_EXPECT(table.IndexOf(ref).Value() == 0);
	SIM_EXPECT(table.Table().Forget(ref) == ResultStatus::ok);
	SIM_EXPECT(table.IndexOf(ref).Error() == ResultStatus::notFound);
	SIM_EXPECT(table.Table().Forget(ref) == ResultStatus::notFound);
}


// Expire frees an idle entry and bumps its generation: a reference taken before the expiry is refused after it.
void TestExpireBumpsGeneration() {
	Idle table;
	Result<VUB::PeerRef> added = table.Table().Add(VUB::Node<1>{{0x0A}});
	SIM_EXPECT(added.IsOk());
	const VUB::PeerRef ref = added.Value();

	SIM_EXPECT(table.Expire(0, nullptr).Value() == 255);
	SIM_EXPECT(table.Expire(60000000, nullptr).Value() == 0);
	SIM_EXPECT(table.IndexOf(ref).Error() == ResultStatus::notFound);
}


// The everyone target is a PeerRef with no index: it is not a table entry and resolves to nothing.
void TestEveryoneNeedsBroadcast() {
	using Bcast = VUB::Address<1, 2, false, true>;
	Bcast table;
	const VUB::PeerRef everyone = table.Table().Everyone();
	SIM_EXPECT(everyone.index == 255);
	SIM_EXPECT(table.IndexOf(everyone).Error() == ResultStatus::notFound);
}


int main() {
	TestStaleRefAfterRemoveAndReAddIsRefused();
	TestLiveRefResolvesAndForgets();
	TestExpireBumpsGeneration();
	TestEveryoneNeedsBroadcast();
	return SimFinish("TestVubPeerRef");
}
