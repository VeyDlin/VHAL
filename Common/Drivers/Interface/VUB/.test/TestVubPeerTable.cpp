#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// Four entries, one address byte, no options: entries come from Add only.
using Table = VUB::Address<1, 4>;

// Two entries that learn an unknown source addressed to this node.
using Learner = VUB::Address<1, 2, false, false, false, true>;

// Four entries that expire after 60 seconds of silence.
using Idle = VUB::Address<1, 4, false, false, false, false, 0, 60000>;


std::span<const uint8> Bytes(const uint8* data, std::size_t size) {
	return std::span<const uint8>(data, size);
}


template<typename Block>
ResultStatus SetOneOwn(Block& block, uint8 value) {
	const uint8 bytes[1] = {value};
	return block.SetOwn(Bytes(bytes, 1));
}


template<typename Block>
ResultStatus AddOne(Block& block, uint8 value, uint8& index) {
	const uint8 bytes[1] = {value};
	Result<uint8> added = block.Add(Bytes(bytes, 1));
	if (added.IsErr()) {
		return added.Error();
	}

	index = added.Value();
	return ResultStatus::ok;
}


// Add fills the entries in order; a used address is invalidParameter; a full table is busy; Remove frees the entry, and the next Add takes
// the first free index.
void TestAddFillsRemovesAndRefuses() {
	Table table;
	uint8 index = 0;
	SIM_EXPECT(AddOne(table, 0x0A, index) == ResultStatus::ok);
	SIM_EXPECT(index == 0);
	SIM_EXPECT(AddOne(table, 0x0B, index) == ResultStatus::ok);
	SIM_EXPECT(index == 1);
	SIM_EXPECT(AddOne(table, 0x0A, index) == ResultStatus::invalidParameter);
	SIM_EXPECT(AddOne(table, 0x0C, index) == ResultStatus::ok);
	SIM_EXPECT(AddOne(table, 0x0D, index) == ResultStatus::ok);
	SIM_EXPECT(index == 3);
	SIM_EXPECT(AddOne(table, 0x0E, index) == ResultStatus::busy);

	SIM_EXPECT(table.Remove(1) == ResultStatus::ok);
	SIM_EXPECT(table.Remove(1) == ResultStatus::notFound);
	SIM_EXPECT(AddOne(table, 0x0E, index) == ResultStatus::ok);
	SIM_EXPECT(index == 1);
	SIM_EXPECT(table.AddressOf(1).Value()[0] == 0x0E);
}


// PeerOf and AddressOf round trip for every used index; an unused index and an unknown address are notFound.
void TestPeerOfAddressOfRoundTrip() {
	Table table;
	uint8 index = 0;
	SIM_EXPECT(AddOne(table, 0x0A, index) == ResultStatus::ok);
	SIM_EXPECT(AddOne(table, 0x0B, index) == ResultStatus::ok);
	for (uint8 peer = 0; peer < 2; peer++) {
		std::span<const uint8> address = table.AddressOf(peer).Value();
		SIM_EXPECT(table.PeerOf(address).Value() == peer);
	}

	SIM_EXPECT(table.AddressOf(2).IsErr());
	const uint8 unknown[1] = {0x0C};
	SIM_EXPECT(table.PeerOf(Bytes(unknown, 1)).Error() == ResultStatus::notFound);
}


// Learn adds an unknown source addressed to this node while there is room. A full table counts the packet as a drop (verdict drop), and
// the table keeps its two entries.
void TestLearnFillsThenDrops() {
	Learner block;
	SIM_EXPECT(SetOneOwn(block, 0x01) == ResultStatus::ok);
	const uint8 fromFive[2] = {0x01, 0x05};
	VUB::Arrival arrival = block.Read(0, Bytes(fromFive, 2), 10).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.peer == 0);
	SIM_EXPECT(block.AddressOf(0).Value()[0] == 0x05);

	const uint8 fromSix[2] = {0x01, 0x06};
	arrival = block.Read(0, Bytes(fromSix, 2), 20).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.peer == 1);

	const uint8 fromSeven[2] = {0x01, 0x07};
	arrival = block.Read(0, Bytes(fromSeven, 2), 30).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::drop);
	SIM_EXPECT(block.PeerOf(Bytes(fromSeven + 1, 1)).IsErr());
	SIM_EXPECT(block.AddressOf(0).Value()[0] == 0x05);
	SIM_EXPECT(block.AddressOf(1).Value()[0] == 0x06);
}


// Without Learn the unknown source is delivered with peer 255 and the table stays empty.
void TestWithoutLearnSourceIsNoPeer() {
	Table table;
	SIM_EXPECT(SetOneOwn(table, 0x01) == ResultStatus::ok);
	const uint8 fromFive[2] = {0x01, 0x05};
	VUB::Arrival arrival = table.Read(0, Bytes(fromFive, 2), 10).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.peer == 255);
	SIM_EXPECT(table.PeerOf(Bytes(fromFive + 1, 1)).IsErr());
}


// Expiry: a peer silent for 60 seconds is freed on the call at that time, not before; the call returns its index, then noPeer.
void TestExpireFreesAfterIdle() {
	Idle table;
	SIM_EXPECT(SetOneOwn(table, 0x01) == ResultStatus::ok);
	uint8 index = 0;
	SIM_EXPECT(AddOne(table, 0x05, index) == ResultStatus::ok);
	const uint8 fromFive[2] = {0x01, 0x05};
	SIM_EXPECT(table.Read(0, Bytes(fromFive, 2), 1000).Value().verdict == VUB::Verdict::own);

	SIM_EXPECT(table.Expire(1000 + 60000000u - 1, nullptr).Value() == 255);
	SIM_EXPECT(table.AddressOf(0).IsOk());
	SIM_EXPECT(table.Expire(1000 + 60000000u, nullptr).Value() == 0);
	SIM_EXPECT(table.AddressOf(0).IsErr());
	SIM_EXPECT(table.Expire(1000 + 60000000u, nullptr).Value() == 255);
}


bool BusyOnZero(uint8 peer) {
	return peer == 0;
}


// A busy peer is kept: with peer 0 busy, the expiry frees peer 1 and not peer 0.
void TestExpireKeepsBusyPeer() {
	Idle table;
	SIM_EXPECT(SetOneOwn(table, 0x01) == ResultStatus::ok);
	uint8 index = 0;
	SIM_EXPECT(AddOne(table, 0x05, index) == ResultStatus::ok);
	SIM_EXPECT(AddOne(table, 0x06, index) == ResultStatus::ok);
	const uint8 fromFive[2] = {0x01, 0x05};
	const uint8 fromSix[2] = {0x01, 0x06};
	SIM_EXPECT(table.Read(0, Bytes(fromFive, 2), 0).Value().verdict == VUB::Verdict::own);
	SIM_EXPECT(table.Read(0, Bytes(fromSix, 2), 0).Value().verdict == VUB::Verdict::own);

	SIM_EXPECT(table.Expire(60000000u, BusyOnZero).Value() == 1);
	SIM_EXPECT(table.Expire(60000000u, BusyOnZero).Value() == 255);
	SIM_EXPECT(table.AddressOf(0).Value()[0] == 0x05);
	SIM_EXPECT(table.AddressOf(1).IsErr());
}


// A peer added with Add and never heard starts its idle time at the first Expire call, so it is not freed at once.
void TestUnheardPeerStartsIdleAtFirstExpire() {
	Idle table;
	uint8 index = 0;
	SIM_EXPECT(AddOne(table, 0x05, index) == ResultStatus::ok);
	SIM_EXPECT(table.Expire(5000, nullptr).Value() == 255);
	SIM_EXPECT(table.Expire(5000 + 60000000u - 1, nullptr).Value() == 255);
	SIM_EXPECT(table.Expire(5000 + 60000000u, nullptr).Value() == 0);
}


// The own address reads back what SetOwn wrote; an all-ones address is refused.
void TestOwnReadsBack() {
	Table table;
	SIM_EXPECT(SetOneOwn(table, 0x07) == ResultStatus::ok);
	SIM_EXPECT(table.Own().Value()[0] == 0x07);
	SIM_EXPECT(SetOneOwn(table, 0xFF) == ResultStatus::invalidParameter);
	SIM_EXPECT(table.Own().Value()[0] == 0x07);
}


int main() {
	TestAddFillsRemovesAndRefuses();
	TestPeerOfAddressOfRoundTrip();
	TestLearnFillsThenDrops();
	TestWithoutLearnSourceIsNoPeer();
	TestExpireFreesAfterIdle();
	TestExpireKeepsBusyPeer();
	TestUnheardPeerStartsIdleAtFirstExpire();
	TestOwnReadsBack();
	return SimFinish("TestVubPeerTable");
}
