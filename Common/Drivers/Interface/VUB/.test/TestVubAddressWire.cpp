#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Contract.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// The built-in block in its three forms: a count byte and forwarding (Wire), the flags byte with the broadcast, the mask and learning
// (Bcast), and width 12 with neither option (Plain). Clamped has a start value of 4 for the count of an own packet.
using Wire = VUB::Address<1, 4, true, false, true, false, 8>;
using Bcast = VUB::Address<1, 8, true, true, true, true, 8>;
using Plain = VUB::Address<12, 1>;
using Clamped = VUB::Address<1, 4, true, false, true, false, 4>;
using Started = VUB::Address<1, 4, true, false, true>;


static_assert(VUB::CheckAddressBlock<Wire>());
static_assert(VUB::CheckAddressBlock<Bcast>());
static_assert(VUB::CheckAddressBlock<Plain>());
static_assert(Wire::header == 3);
static_assert(Bcast::header == 5);
static_assert(Plain::header == 24);


std::span<const uint8> Bytes(const uint8* data, std::size_t size) {
	return std::span<const uint8>(data, size);
}


template<typename Block>
ResultStatus SetOneOwn(Block& block, uint8 value) {
	const uint8 bytes[1] = {value};
	return block.SetOwn(Bytes(bytes, 1));
}


// Node 0x03 takes the packet 08 03 01 (count 8, dst 0x03, src 0x01) as its own: the header is 3 bytes and the payload follows.
void TestWireDeliveredToDestination() {
	Wire block;
	const uint8 peerOne[1] = {0x01};
	SIM_EXPECT(SetOneOwn(block, 0x03) == ResultStatus::ok);
	SIM_EXPECT(block.Add(Bytes(peerOne, 1)).IsOk());
	const uint8 packet[4] = {0x08, 0x03, 0x01, 0x55};
	VUB::Arrival arrival = block.Read(0, Bytes(packet, 4), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.consumed == 3);
	SIM_EXPECT(arrival.reach == VUB::Reach::own);
	SIM_EXPECT(arrival.peer == 0);
	SIM_EXPECT(arrival.source[0] == 0x01);
	SIM_EXPECT(arrival.destination[0] == 0x03);
}


// A packet for this node at count 0 is still delivered (row 5 does not depend on the count).
void TestWireDestinationTakesCountZero() {
	Wire block;
	SIM_EXPECT(SetOneOwn(block, 0x03) == ResultStatus::ok);
	const uint8 packet[3] = {0x00, 0x03, 0x01};
	VUB::Arrival arrival = block.Read(0, Bytes(packet, 3), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.consumed == 3);
}


// Node 0x02 forwards 08 03 01: the verdict is forward, nothing is removed (consumed 0), and Forwarded lowers the count to 07.
void TestWireForwardsAndLowersCount() {
	Wire block;
	SIM_EXPECT(SetOneOwn(block, 0x02) == ResultStatus::ok);
	uint8 packet[4] = {0x08, 0x03, 0x01, 0x55};
	VUB::Arrival arrival = block.Read(0, Bytes(packet, 4), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::forward);
	SIM_EXPECT(arrival.consumed == 0);
	block.Forwarded(std::span<uint8>(packet, 4));
	SIM_EXPECT(packet[0] == 0x07);
	SIM_EXPECT(packet[1] == 0x03);
	SIM_EXPECT(packet[2] == 0x01);
	SIM_EXPECT(packet[3] == 0x55);
}


// The forwarder lowers a count above its own start value to that value first: a count of 255 at a node with TtlStart 4 goes on with 3,
// not 254. A count at or below the start value takes the ordinary one per hop.
void TestWireClampsTheCountToTheStartValue() {
	Clamped block;
	SIM_EXPECT(SetOneOwn(block, 0x02) == ResultStatus::ok);
	uint8 high[4] = {0xFF, 0x03, 0x01, 0x55};
	SIM_EXPECT(block.Read(0, Bytes(high, 4), 0).Value().verdict == VUB::Verdict::forward);
	block.Forwarded(std::span<uint8>(high, 4));
	SIM_EXPECT(high[0] == 0x03);
	uint8 low[4] = {0x03, 0x03, 0x01, 0x55};
	block.Forwarded(std::span<uint8>(low, 4));
	SIM_EXPECT(low[0] == 0x02);
}


// Without TtlStart the count of an own packet is 16 (design 6.3): 10 03 01 55.
void TestWireDefaultStartIsSixteen() {
	Started block;
	SIM_EXPECT(SetOneOwn(block, 0x01) == ResultStatus::ok);
	const uint8 peerThree[1] = {0x03};
	SIM_EXPECT(block.Add(Bytes(peerThree, 1)).Value() == 0);
	VUB::AddressMeta meta;
	meta.peer = 0;
	const uint8 payload[1] = {0x55};
	uint8 out[4] = {};
	SIM_EXPECT(block.Add(meta, Bytes(payload, 1), std::span<uint8>(out, 4)).Value() == 4);
	SIM_EXPECT(out[0] == 0x10);
	SIM_EXPECT(out[1] == 0x03);
	SIM_EXPECT(out[2] == 0x01);
	SIM_EXPECT(out[3] == 0x55);
}


// The same packet at count 0 at a node that is not its destination is dropped (row 9). Forwarded does not take the count below 0.
void TestWireCountZeroEndsThePacket() {
	Wire block;
	SIM_EXPECT(SetOneOwn(block, 0x02) == ResultStatus::ok);
	const uint8 packet[3] = {0x00, 0x03, 0x01};
	SIM_EXPECT(block.Read(0, Bytes(packet, 3), 0).Value().verdict == VUB::Verdict::drop);
	uint8 copy[3] = {0x00, 0x03, 0x01};
	block.Forwarded(std::span<uint8>(copy, 3));
	SIM_EXPECT(copy[0] == 0x00);
}


// Refused packets: a short header, an all-ones source, and a source equal to this node's own address. Each is dropped.
void TestWireRefusesMalformed() {
	Wire block;
	SIM_EXPECT(SetOneOwn(block, 0x02) == ResultStatus::ok);
	const uint8 shortHeader[2] = {0x08, 0x03};
	SIM_EXPECT(block.Read(0, Bytes(shortHeader, 2), 0).Value().verdict == VUB::Verdict::drop);
	const uint8 allOnesSource[3] = {0x08, 0x03, 0xFF};
	SIM_EXPECT(block.Read(0, Bytes(allOnesSource, 3), 0).Value().verdict == VUB::Verdict::drop);
	const uint8 loop[3] = {0x08, 0x03, 0x02};
	SIM_EXPECT(block.Read(0, Bytes(loop, 3), 0).Value().verdict == VUB::Verdict::drop);
}


// The flags byte: a reserved bit (any bit above bit 0) refuses the packet.
void TestBroadcastRefusesReservedFlags() {
	Bcast block;
	SIM_EXPECT(SetOneOwn(block, 0x03) == ResultStatus::ok);
	const uint8 packet[4] = {0x02, 0x08, 0xFF, 0x01};
	SIM_EXPECT(block.Read(0, Bytes(packet, 4), 0).Value().verdict == VUB::Verdict::drop);
}


// Broadcast 00 08 FF 01 (flags 0, count 8, dst all ones, src 0x01): node 0x03 delivers it and forwards it (ownAndForward, reach everyone).
// At count 0 the same bytes are delivered only.
void TestBroadcastDeliversAndForwards() {
	Bcast block;
	SIM_EXPECT(SetOneOwn(block, 0x03) == ResultStatus::ok);
	const uint8 packet[5] = {0x00, 0x08, 0xFF, 0x01, 0x55};
	VUB::Arrival arrival = block.Read(0, Bytes(packet, 5), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::ownAndForward);
	SIM_EXPECT(arrival.consumed == 4);
	SIM_EXPECT(arrival.reach == VUB::Reach::everyone);

	const uint8 atZero[5] = {0x00, 0x00, 0xFF, 0x01, 0x55};
	arrival = block.Read(0, Bytes(atZero, 5), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.reach == VUB::Reach::everyone);
	SIM_EXPECT(arrival.consumed == 4);
}


// Mask 01 08 40 01 F0 (flags 1, count 8, value 0x40, src 0x01, mask 0xF0). A node at 0x40 matches the mask: delivered and forwarded (row
// 7, decision 6). At count 0 it is delivered only. A node at 0x21 does not match (0x20 is not 0x40): it forwards.
void TestMaskMatchesDeliversAndForwards() {
	Bcast block;
	SIM_EXPECT(SetOneOwn(block, 0x40) == ResultStatus::ok);
	const uint8 packet[6] = {0x01, 0x08, 0x40, 0x01, 0xF0, 0x55};
	VUB::Arrival arrival = block.Read(0, Bytes(packet, 6), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::ownAndForward);
	SIM_EXPECT(arrival.consumed == 5);
	SIM_EXPECT(arrival.reach == VUB::Reach::mask);
	SIM_EXPECT(arrival.destination[0] == 0x40);

	const uint8 atZero[5] = {0x01, 0x00, 0x40, 0x01, 0xF0};
	arrival = block.Read(0, Bytes(atZero, 5), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.reach == VUB::Reach::mask);

	Bcast other;
	SIM_EXPECT(SetOneOwn(other, 0x21) == ResultStatus::ok);
	arrival = other.Read(0, Bytes(packet, 5), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::forward);
	SIM_EXPECT(arrival.consumed == 0);
}


// Width 12, no count and no flags: the header is 24 bytes (dst, then src). The destination is this node, so the packet is delivered with
// the header removed; the source is in the table at index 0 once it is added.
void TestWidthTwelveHeader() {
	Plain block;
	const uint8 own[12] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
	const uint8 src[12] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C};
	SIM_EXPECT(block.SetOwn(Bytes(own, 12)) == ResultStatus::ok);
	uint8 packet[25] = {};
	for (std::size_t i = 0; i < 12; i++) {
		packet[i] = own[i];
		packet[12 + i] = src[i];
	}

	packet[24] = 0x99;
	VUB::Arrival arrival = block.Read(0, Bytes(packet, 25), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.consumed == 24);
	SIM_EXPECT(arrival.peer == 255);
	SIM_EXPECT(block.Add(Bytes(src, 12)).Value() == 0);
	arrival = block.Read(0, Bytes(packet, 25), 0).Value();
	SIM_EXPECT(arrival.peer == 0);
}


// Add writes the header for the destination peer, the count (TtlStart 8) and this node's address, then the payload: 08 03 01 55.
void TestAddWritesCountAndOwnSource() {
	Wire block;
	SIM_EXPECT(SetOneOwn(block, 0x01) == ResultStatus::ok);
	const uint8 peerThree[1] = {0x03};
	SIM_EXPECT(block.Add(Bytes(peerThree, 1)).Value() == 0);
	VUB::AddressMeta meta;
	meta.peer = 0;
	const uint8 payload[1] = {0x55};
	uint8 out[4] = {};
	std::size_t length = block.Add(meta, Bytes(payload, 1), std::span<uint8>(out, 4)).Value();
	SIM_EXPECT(length == 4);
	SIM_EXPECT(out[0] == 0x08);
	SIM_EXPECT(out[1] == 0x03);
	SIM_EXPECT(out[2] == 0x01);
	SIM_EXPECT(out[3] == 0x55);
}


// A broadcast Add writes flags 0, count 8, dst FF and the source; a mask Add is not sent by this block; an unknown peer is notFound.
void TestAddBroadcastAndRefusals() {
	Bcast block;
	SIM_EXPECT(SetOneOwn(block, 0x01) == ResultStatus::ok);
	VUB::AddressMeta meta;
	meta.reach = VUB::Reach::everyone;
	uint8 out[5] = {};
	std::size_t length = block.Add(meta, std::span<const uint8>(), std::span<uint8>(out, 5)).Value();
	SIM_EXPECT(length == 4);
	SIM_EXPECT(out[0] == 0x00);
	SIM_EXPECT(out[1] == 0x08);
	SIM_EXPECT(out[2] == 0xFF);
	SIM_EXPECT(out[3] == 0x01);

	meta.reach = VUB::Reach::mask;
	SIM_EXPECT(block.Add(meta, std::span<const uint8>(), std::span<uint8>(out, 5)).Error() == ResultStatus::notSupported);

	VUB::AddressMeta unknown;
	unknown.peer = 3;
	SIM_EXPECT(block.Add(unknown, std::span<const uint8>(), std::span<uint8>(out, 5)).Error() == ResultStatus::notFound);
}


int main() {
	TestWireDeliveredToDestination();
	TestWireDestinationTakesCountZero();
	TestWireForwardsAndLowersCount();
	TestWireClampsTheCountToTheStartValue();
	TestWireDefaultStartIsSixteen();
	TestWireCountZeroEndsThePacket();
	TestWireRefusesMalformed();
	TestBroadcastRefusesReservedFlags();
	TestBroadcastDeliversAndForwards();
	TestMaskMatchesDeliversAndForwards();
	TestWidthTwelveHeader();
	TestAddWritesCountAndOwnSource();
	TestAddBroadcastAndRefusals();
	return SimFinish("TestVubAddressWire");
}
