#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Contract.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// A complete address block with a fixed table of two peers, each with a one-byte address. The packet's first byte is the sender's
// table index; the node's own address is 0x01. The table is fixed, so Add(address) and Remove(peer) are not supported.
class FixedAddressBlock {
public:
	static constexpr std::size_t header = 1;
	static constexpr std::size_t peerCount = 2;
	static constexpr std::size_t addressBytes = 1;
	static constexpr uint32 fingerprint = 0x0A0B0001;


private:
	uint8 table[peerCount][addressBytes] = {{0x0A}, {0x0B}};
	uint8 own[addressBytes] = {0x01};


public:
	Result<std::size_t> Add(const VUB::AddressMeta& meta, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < header + in.size()) {
			return ResultStatus::busy;
		}

		out[0] = meta.peer;
		for (std::size_t i = 0; i < in.size(); i++) {
			out[header + i] = in[i];
		}

		return header + in.size();
	}


	Result<VUB::Arrival> Read(uint8 port, std::span<const uint8> packet, uint32 nowUs) {
		(void)port;
		(void)nowUs;
		VUB::Arrival arrival;
		if (packet.empty() || packet[0] >= peerCount) {
			arrival.verdict = VUB::Verdict::drop;
			return arrival;
		}

		arrival.consumed = header;
		arrival.peer = packet[0];
		arrival.verdict = VUB::Verdict::own;
		arrival.reach = VUB::Reach::own;
		arrival.source = AddressOf(packet[0]).Value();
		return arrival;
	}


	Result<uint8> PeerOf(std::span<const uint8> address) const {
		if (address.size() != addressBytes) {
			return ResultStatus::notFound;
		}

		for (uint8 peer = 0; peer < peerCount; peer++) {
			if (table[peer][0] == address[0]) {
				return peer;
			}
		}

		return ResultStatus::notFound;
	}


	Result<std::span<const uint8>> AddressOf(uint8 peer) const {
		if (peer >= peerCount) {
			return ResultStatus::notFound;
		}

		return std::span<const uint8>(table[peer], addressBytes);
	}


	Result<uint8> Add(std::span<const uint8> address) {
		(void)address;
		return ResultStatus::notSupported;
	}


	ResultStatus Remove(uint8 peer) {
		(void)peer;
		return ResultStatus::notSupported;
	}


	Result<std::span<const uint8>> Own() const {
		return std::span<const uint8>(own, addressBytes);
	}


	ResultStatus SetOwn(std::span<const uint8> address) {
		if (address.size() != addressBytes) {
			return ResultStatus::notSupported;
		}

		own[0] = address[0];
		return ResultStatus::ok;
	}
};


// The required members are checked by the contract. A complete block passes.
static_assert(VUB::CheckAddressBlock<FixedAddressBlock>());


// The verdicts keep the order of the contract's table: own, forward, ownAndForward, ignore, drop.
static_assert(static_cast<uint8>(VUB::Verdict::own) == 0);
static_assert(static_cast<uint8>(VUB::Verdict::drop) == 4);


// An arrival that a block has not filled: no header bytes taken, peer 255 (not in the table), drop, reach own.
void TestArrivalDefaults() {
	VUB::Arrival arrival;
	SIM_EXPECT(arrival.consumed == 0);
	SIM_EXPECT(arrival.peer == 255);
	SIM_EXPECT(arrival.verdict == VUB::Verdict::drop);
	SIM_EXPECT(arrival.reach == VUB::Reach::own);
	SIM_EXPECT(arrival.source.empty());
	SIM_EXPECT(arrival.destination.empty());
}


// A packet from peer 1 is delivered: the header byte is taken, the peer is 1, and the source is peer 1's address 0x0B.
void TestFakeWalkDeliversKnownSender() {
	FixedAddressBlock block;
	const uint8 packet[2] = {0x01, 0x55};
	VUB::Arrival arrival = block.Read(0, std::span<const uint8>(packet, 2), 100).Value();
	SIM_EXPECT(arrival.consumed == 1);
	SIM_EXPECT(arrival.peer == 1);
	SIM_EXPECT(arrival.verdict == VUB::Verdict::own);
	SIM_EXPECT(arrival.reach == VUB::Reach::own);
	SIM_EXPECT(arrival.source.size() == 1);
	SIM_EXPECT(arrival.source[0] == 0x0B);
}


// A sender that is not in the table is dropped, with peer 255.
void TestFakeWalkDropsUnknownSender() {
	FixedAddressBlock block;
	const uint8 packet[1] = {0x07};
	VUB::Arrival arrival = block.Read(0, std::span<const uint8>(packet, 1), 100).Value();
	SIM_EXPECT(arrival.verdict == VUB::Verdict::drop);
	SIM_EXPECT(arrival.peer == 255);
	SIM_EXPECT(arrival.consumed == 0);
}


// The contract's round trip: PeerOf(AddressOf(p)) is p for every used index.
void TestPeerOfAddressOfRoundTrip() {
	FixedAddressBlock block;
	for (uint8 peer = 0; peer < FixedAddressBlock::peerCount; peer++) {
		std::span<const uint8> address = block.AddressOf(peer).Value();
		SIM_EXPECT(block.PeerOf(address).IsOk());
		SIM_EXPECT(block.PeerOf(address).Value() == peer);
	}

	SIM_EXPECT(block.AddressOf(2).IsErr());
}


// Add(meta, in, out) writes the header for meta.peer, then the payload, and returns the length; too little room is busy.
void TestAddWritesHeaderThenPayload() {
	FixedAddressBlock block;
	VUB::AddressMeta meta;
	meta.peer = 1;
	const uint8 payload[1] = {0x42};
	uint8 out[2] = {0, 0};
	std::size_t length = block.Add(meta, std::span<const uint8>(payload, 1), std::span<uint8>(out, 2)).Value();
	SIM_EXPECT(length == 2);
	SIM_EXPECT(out[0] == 1);
	SIM_EXPECT(out[1] == 0x42);

	uint8 small[1] = {0};
	SIM_EXPECT(block.Add(meta, std::span<const uint8>(payload, 1), std::span<uint8>(small, 1)).Error() == ResultStatus::busy);
}


// A fixed table refuses a new entry and a removal; the own address reads back what SetOwn wrote.
void TestFixedTableRefusesChanges() {
	FixedAddressBlock block;
	const uint8 address[1] = {0x0C};
	SIM_EXPECT(block.Add(std::span<const uint8>(address, 1)).Error() == ResultStatus::notSupported);
	SIM_EXPECT(block.Remove(0) == ResultStatus::notSupported);
	SIM_EXPECT(block.Own().Value()[0] == 0x01);
	SIM_EXPECT(block.SetOwn(std::span<const uint8>(address, 1)) == ResultStatus::ok);
	SIM_EXPECT(block.Own().Value()[0] == 0x0C);
}


int main() {
	TestArrivalDefaults();
	TestFakeWalkDeliversKnownSender();
	TestFakeWalkDropsUnknownSender();
	TestPeerOfAddressOfRoundTrip();
	TestAddWritesHeaderThenPayload();
	TestFixedTableRefusesChanges();
	return SimFinish("TestVubAddressContract");
}
