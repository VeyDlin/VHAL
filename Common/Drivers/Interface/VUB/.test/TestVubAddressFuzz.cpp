#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/UserBlocks.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// Random packets of every length from 0 to the largest header plus 4, for the built-in block in its forms and for both user blocks.
// Expectations: no read past the packet (every consumed count is within it), one of the five verdicts, and a packet that is refused (an
// error or the verdict drop) never changes the table.
static constexpr std::size_t snapshotBytes = 128;
static constexpr std::size_t snapshotStride = 13;
static constexpr std::size_t packetsPerLength = 300;


// A deterministic generator, so a failure repeats.
class Lcg {
public:
	uint32 state = 0x2545F491;


public:
	uint8 Next() {
		state = state * 1664525u + 1013904223u;
		return static_cast<uint8>(state >> 24);
	}
};


// The table of a block as bytes: for each peer, a used flag and up to twelve address bytes.
template<typename Block>
std::array<uint8, snapshotBytes> Snapshot(const Block& block) {
	std::array<uint8, snapshotBytes> out{};
	for (std::size_t peer = 0; peer < Block::peerCount; peer++) {
		Result<std::span<const uint8>> address = block.AddressOf(static_cast<uint8>(peer));
		out[peer * snapshotStride] = address.IsOk() ? 1 : 0;
		if (address.IsOk()) {
			for (std::size_t i = 0; i < address.Value().size() && i < 12; i++) {
				out[peer * snapshotStride + 1 + i] = address.Value()[i];
			}
		}
	}

	return out;
}


template<typename Block>
void FuzzBlock(Block& block) {
	Lcg random;
	const std::size_t longest = Block::header + 4;
	for (std::size_t length = 0; length <= longest; length++) {
		for (std::size_t round = 0; round < packetsPerLength; round++) {
			uint8 packet[32] = {};
			for (std::size_t i = 0; i < length; i++) {
				packet[i] = random.Next();
			}

			const std::span<const uint8> view(packet, length);
			const std::array<uint8, snapshotBytes> before = Snapshot(block);
			Result<VUB::Arrival> result = block.Read(0, view, round * 1000u);
			if (result.IsErr()) {
				SIM_EXPECT(Snapshot(block) == before);
				continue;
			}

			const VUB::Arrival arrival = result.Value();
			const bool verdictKnown = arrival.verdict == VUB::Verdict::own || arrival.verdict == VUB::Verdict::forward || arrival.verdict == VUB::Verdict::ownAndForward || arrival.verdict == VUB::Verdict::ignore || arrival.verdict == VUB::Verdict::drop;
			SIM_EXPECT(verdictKnown);
			if (arrival.verdict == VUB::Verdict::drop) {
				SIM_EXPECT(Snapshot(block) == before);
			}

			if (arrival.verdict == VUB::Verdict::own || arrival.verdict == VUB::Verdict::ownAndForward) {
				SIM_EXPECT(arrival.consumed <= length);
			}
		}
	}
}


// The built-in block in its forms: the plain one, the count and the flags, and a learner with a full table.
void TestBuiltInPlainFuzz() {
	VUB::Address<1, 4> block;
	uint8 own = 0x01;
	block.SetOwn(std::span<const uint8>(&own, 1));
	FuzzBlock(block);
}


void TestBuiltInCountFuzz() {
	VUB::Address<1, 4, true, false, true, false, 8> block;
	uint8 own = 0x02;
	block.SetOwn(std::span<const uint8>(&own, 1));
	FuzzBlock(block);
}


void TestBuiltInBroadcastLearnFuzz() {
	VUB::Address<1, 2, true, true, true, true, 8> block;
	uint8 own = 0x03;
	block.SetOwn(std::span<const uint8>(&own, 1));
	FuzzBlock(block);
}


void TestBuiltInWidthTwelveFuzz() {
	VUB::Address<12, 2> block;
	uint8 own[12] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
	block.SetOwn(std::span<const uint8>(own, 12));
	FuzzBlock(block);
}


void TestMasterFuzz() {
	Poll::MasterSlaves<4> block;
	uint8 slave = 0x02;
	block.Add(std::span<const uint8>(&slave, 1));
	FuzzBlock(block);
}


void TestSlaveFuzz() {
	Poll::Slave block;
	uint8 own = 0x02;
	block.SetOwn(std::span<const uint8>(&own, 1));
	FuzzBlock(block);
}


void TestFlashPeersFuzz() {
	Poll::FlashPeers<2> block(std::array<uint8, 2>{0x0A, 0x0B});
	FuzzBlock(block);
}


int main() {
	TestBuiltInPlainFuzz();
	TestBuiltInCountFuzz();
	TestBuiltInBroadcastLearnFuzz();
	TestBuiltInWidthTwelveFuzz();
	TestMasterFuzz();
	TestSlaveFuzz();
	TestFlashPeersFuzz();
	return SimFinish("TestVubAddressFuzz");
}
