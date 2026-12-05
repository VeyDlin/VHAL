#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Contract.h>
#include <Drivers/Interface/VUB/Address/UserBlocks.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The two blocks of design 2.4 satisfy the contract.
static_assert(VUB::CheckAddressBlock<Poll::MasterSlaves<4>>());
static_assert(VUB::CheckAddressBlock<Poll::Slave>());
static_assert(VUB::CheckAddressBlock<Poll::FlashPeers<2>>());


std::span<const uint8> Bytes(const uint8* data, std::size_t size) {
	return std::span<const uint8>(data, size);
}


template<typename Block>
ResultStatus SetOneOwn(Block& block, uint8 value) {
	const uint8 bytes[1] = {value};
	return block.SetOwn(Bytes(bytes, 1));
}


template<typename Block>
ResultStatus AddOne(Block& block, uint8 value) {
	const uint8 bytes[1] = {value};
	Result<uint8> added = block.Add(Bytes(bytes, 1));
	return added.IsOk() ? ResultStatus::ok : added.Error();
}


// Block A, master: slaves 0x02 and 0x03 are added. A request to slave 1 (0x03) is written 03 42; a broadcast request is notSupported.
void TestMasterAddsRequestToSlave() {
	Poll::MasterSlaves<4> master;
	SIM_EXPECT(AddOne(master, 0x02) == ResultStatus::ok);
	SIM_EXPECT(AddOne(master, 0x03) == ResultStatus::ok);
	VUB::AddressMeta meta;
	meta.peer = 1;
	const uint8 payload[1] = {0x42};
	uint8 out[2] = {};
	SIM_EXPECT(master.Add(meta, Bytes(payload, 1), std::span<uint8>(out, 2)).Value() == 2);
	SIM_EXPECT(out[0] == 0x03);
	SIM_EXPECT(out[1] == 0x42);

	meta.reach = VUB::Reach::everyone;
	SIM_EXPECT(master.Add(meta, Bytes(payload, 1), std::span<uint8>(out, 2)).Error() == ResultStatus::notSupported);
}


// Block A, master: a packet from slave 0x03 is delivered with peer 1 and its address as the source; an unknown slave is ignored, not an
// error; an empty packet is refused.
void TestMasterReadsFromSlaves() {
	Poll::MasterSlaves<4> master;
	SIM_EXPECT(AddOne(master, 0x02) == ResultStatus::ok);
	SIM_EXPECT(AddOne(master, 0x03) == ResultStatus::ok);
	const uint8 fromThree[2] = {0x03, 0x55};
	VUB::Arrival arrival = master.Read(0, Bytes(fromThree, 2), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.consumed == 1);
	SIM_EXPECT(arrival.peer == 1);
	SIM_EXPECT(arrival.source[0] == 0x03);

	const uint8 fromSeven[2] = {0x07, 0x55};
	arrival = master.Read(0, Bytes(fromSeven, 2), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::ignore);
	SIM_EXPECT(arrival.peer == 255);

	SIM_EXPECT(master.Read(0, std::span<const uint8>(), 0).IsErr());
}


// Block A, master: Add of an address already used is invalidParameter; 0x00 and 0xFF are refused; a full table is busy.
void TestMasterRefusesAddresses() {
	Poll::MasterSlaves<2> master;
	SIM_EXPECT(AddOne(master, 0x02) == ResultStatus::ok);
	SIM_EXPECT(AddOne(master, 0x02) == ResultStatus::invalidParameter);
	SIM_EXPECT(AddOne(master, 0x00) == ResultStatus::invalidParameter);
	SIM_EXPECT(AddOne(master, 0xFF) == ResultStatus::invalidParameter);
	SIM_EXPECT(AddOne(master, 0x03) == ResultStatus::ok);
	SIM_EXPECT(AddOne(master, 0x04) == ResultStatus::busy);
	SIM_EXPECT(master.Own().Value()[0] == 0x00);
	SIM_EXPECT(SetOneOwn(master, 0x05) == ResultStatus::notSupported);
}


// Block A, slave: its source is the master, 0x00; its own byte is delivered; 0xFF is delivered as everyone; another slave's byte is
// ignored, not counted; a request from the slave to the master is the byte of its own address followed by the payload.
void TestSlaveReadsItsOwnByte() {
	Poll::Slave slave;
	SIM_EXPECT(SetOneOwn(slave, 0x02) == ResultStatus::ok);
	const uint8 toSelf[2] = {0x02, 0x42};
	VUB::Arrival arrival = slave.Read(0, Bytes(toSelf, 2), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.consumed == 1);
	SIM_EXPECT(arrival.reach == VUB::Reach::own);
	SIM_EXPECT(arrival.peer == 0);
	SIM_EXPECT(arrival.source[0] == 0x00);

	const uint8 everyone[2] = {0xFF, 0x42};
	arrival = slave.Read(0, Bytes(everyone, 2), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.reach == VUB::Reach::everyone);

	const uint8 other[2] = {0x05, 0x42};
	arrival = slave.Read(0, Bytes(other, 2), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::ignore);

	SIM_EXPECT(slave.Read(0, std::span<const uint8>(), 0).IsErr());
}


// Block A, slave: the answer is written with its own address first; the slave's only peer is the master, index 0, address 0x00; Add and
// Remove are not supported, and a broadcast (reach everyone) is refused with notSupported (item G).
void TestSlaveWritesAndRefuses() {
	Poll::Slave slave;
	SIM_EXPECT(SetOneOwn(slave, 0x02) == ResultStatus::ok);
	VUB::AddressMeta meta;
	const uint8 payload[1] = {0x42};
	uint8 out[2] = {};
	SIM_EXPECT(slave.Add(meta, Bytes(payload, 1), std::span<uint8>(out, 2)).Value() == 2);
	SIM_EXPECT(out[0] == 0x02);
	SIM_EXPECT(out[1] == 0x42);

	meta.reach = VUB::Reach::everyone;
	SIM_EXPECT(slave.Add(meta, Bytes(payload, 1), std::span<uint8>(out, 2)).Error() == ResultStatus::notSupported);
	SIM_EXPECT(AddOne(slave, 0x09) == ResultStatus::notSupported);
	SIM_EXPECT(slave.Remove(0) == ResultStatus::notSupported);
	SIM_EXPECT(slave.PeerOf(Bytes(out, 1)).IsErr());
	const uint8 master[1] = {0x00};
	SIM_EXPECT(slave.PeerOf(Bytes(master, 1)).Value() == 0);
	SIM_EXPECT(slave.AddressOf(0).Value()[0] == 0x00);
	SIM_EXPECT(slave.AddressOf(1).IsErr());
	SIM_EXPECT(SetOneOwn(slave, 0x00) == ResultStatus::invalidParameter);
}


// Block B: a request to peer 1 (0x0B) is written 0B 01 42; the header is two bytes, destination then source.
void TestFlashPeersAddsDestinationAndSource() {
	Poll::FlashPeers<2> peers(std::array<uint8, 2>{0x0A, 0x0B});
	VUB::AddressMeta meta;
	meta.peer = 1;
	const uint8 payload[1] = {0x42};
	uint8 out[3] = {};
	SIM_EXPECT(peers.Add(meta, Bytes(payload, 1), std::span<uint8>(out, 3)).Value() == 3);
	SIM_EXPECT(out[0] == 0x0B);
	SIM_EXPECT(out[1] == 0x01);
	SIM_EXPECT(out[2] == 0x42);
}


// Block B: a packet 01 0A 55 from peer 0 is delivered with consumed 2 and peer 0; FF 0B 55 is delivered as everyone from peer 1; 05 0A is
// ignored; a short packet is refused. Add and Remove are not supported, so no index is ever freed.
void TestFlashPeersReadsAndRefuses() {
	Poll::FlashPeers<2> peers(std::array<uint8, 2>{0x0A, 0x0B});
	const uint8 fromZero[3] = {0x01, 0x0A, 0x55};
	VUB::Arrival arrival = peers.Read(0, Bytes(fromZero, 3), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.consumed == 2);
	SIM_EXPECT(arrival.peer == 0);
	SIM_EXPECT(arrival.source[0] == 0x0A);
	SIM_EXPECT(arrival.destination[0] == 0x01);

	const uint8 everyone[3] = {0xFF, 0x0B, 0x55};
	arrival = peers.Read(0, Bytes(everyone, 3), 0).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.reach == VUB::Reach::everyone);
	SIM_EXPECT(arrival.peer == 1);

	const uint8 other[3] = {0x05, 0x0A, 0x55};
	SIM_EXPECT(peers.Read(0, Bytes(other, 3), 0).Value().verdict == VUB::Verdict::ignore);

	const uint8 shortPacket[1] = {0x01};
	SIM_EXPECT(peers.Read(0, Bytes(shortPacket, 1), 0).IsErr());
	SIM_EXPECT(AddOne(peers, 0x0C) == ResultStatus::notSupported);
	SIM_EXPECT(peers.Remove(0) == ResultStatus::notSupported);
}


int main() {
	TestMasterAddsRequestToSlave();
	TestMasterReadsFromSlaves();
	TestMasterRefusesAddresses();
	TestSlaveReadsItsOwnByte();
	TestSlaveWritesAndRefuses();
	TestFlashPeersAddsDestinationAndSource();
	TestFlashPeersReadsAndRefuses();
	return SimFinish("TestVubAddressBlocks");
}
