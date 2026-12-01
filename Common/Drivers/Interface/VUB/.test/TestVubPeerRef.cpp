#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>


// Two entries, one address byte, no options.
using Table = VUB::Address<1, 2>;

// Four entries that expire after 60 seconds of silence.
using Idle = VUB::Address<1, 4, false, false, false, false, 0, 60000>;

using Ref = VUB::PeerRef<1>;
using Node = VUB::Node<1>;


// A reference holds the address of its node, so a counter cannot wrap onto another node. The slot 0 is removed 256 times, the last
// time for node 0x0C: the reference to node 0x0A, kept from before, is refused and names nothing.
void TestChurnedSlotRefusesOldRef() {
	Table table;
	Result<Ref> first = table.Table().Add(Node{{0x0A}});
	SIM_EXPECT(first.IsOk());
	const Ref kept = first.Value();
	SIM_EXPECT(kept.index == 0);
	SIM_EXPECT(table.Table().Forget(kept) == ResultStatus::ok);

	// The removal above is the first of slot 0's removals; these 255 add and remove node 0x0B in slot 0: 256 removals in all.
	for (int cycle = 0; cycle < 255; cycle++) {
		Result<Ref> other = table.Table().Add(Node{{0x0B}});
		SIM_EXPECT(other.IsOk());
		SIM_EXPECT(other.Value().index == 0);
		SIM_EXPECT(table.Table().Forget(other.Value()) == ResultStatus::ok);
	}

	Result<Ref> last = table.Table().Add(Node{{0x0C}});
	SIM_EXPECT(last.IsOk());
	SIM_EXPECT(last.Value().index == 0);
	SIM_EXPECT(table.IndexOf(kept).Error() == ResultStatus::notFound);
	SIM_EXPECT(table.Table().Forget(kept) == ResultStatus::notFound);
	SIM_EXPECT(table.IndexOf(last.Value()).Value() == 0);
}


// A node removed and re-added in another slot: the reference kept from before resolves to the node's new slot.
void TestMovedNodeResolvesToNewSlot() {
	Table table;
	Result<Ref> first = table.Table().Add(Node{{0x0A}});
	SIM_EXPECT(first.IsOk());
	const Ref kept = first.Value();
	SIM_EXPECT(table.Table().Forget(kept) == ResultStatus::ok);

	Result<Ref> other = table.Table().Add(Node{{0x0B}});
	SIM_EXPECT(other.IsOk());
	SIM_EXPECT(other.Value().index == 0);

	Result<Ref> moved = table.Table().Add(Node{{0x0A}});
	SIM_EXPECT(moved.IsOk());
	SIM_EXPECT(moved.Value().index == 1);

	Result<uint8> found = table.IndexOf(kept);
	SIM_EXPECT(found.IsOk());
	SIM_EXPECT(found.Value() == 1);
}


// A reference to an address that was never added is refused, even when its hint names a used slot. A hint on a free slot does not
// matter when the address is in the table: the lookup searches by address.
void TestNeverAddedAddressIsRefused() {
	Table table;
	SIM_EXPECT(table.Table().Add(Node{{0x0A}}).IsOk());

	const Ref stranger{0, Node{{0x0C}}};
	SIM_EXPECT(table.IndexOf(stranger).Error() == ResultStatus::notFound);
	SIM_EXPECT(table.Table().Forget(stranger) == ResultStatus::notFound);

	const Ref byAddress{1, Node{{0x0A}}};
	SIM_EXPECT(table.IndexOf(byAddress).IsOk());
	SIM_EXPECT(table.IndexOf(byAddress).Value() == 0);
}


// A reference is the index hint and the address: 2 bytes at Width 1, as before the address was held.
void TestRefSizeAtWidthOne() {
	SIM_EXPECT(sizeof(Ref) == 2);
}


// Expire frees an idle entry: a reference taken before the expiry is refused after it.
void TestExpireFreesRef() {
	Idle table;
	Result<Ref> added = table.Table().Add(Node{{0x0A}});
	SIM_EXPECT(added.IsOk());
	const Ref ref = added.Value();

	SIM_EXPECT(table.Expire(0, nullptr).Value() == 255);
	SIM_EXPECT(table.Expire(60000000, nullptr).Value() == 0);
	SIM_EXPECT(table.IndexOf(ref).Error() == ResultStatus::notFound);
}


// The everyone target is a reference with no table index: it resolves to nothing.
void TestEveryoneNeedsBroadcast() {
	using Bcast = VUB::Address<1, 2, false, true>;
	Bcast table;
	const Ref everyone = table.Table().Everyone();
	SIM_EXPECT(everyone.index == 255);
	SIM_EXPECT(table.IndexOf(everyone).Error() == ResultStatus::notFound);
}


int main() {
	TestChurnedSlotRefusesOldRef();
	TestMovedNodeResolvesToNewSlot();
	TestNeverAddedAddressIsRefused();
	TestRefSizeAtWidthOne();
	TestExpireFreesRef();
	TestEveryoneNeedsBroadcast();
	return SimFinish("TestVubPeerRef");
}
