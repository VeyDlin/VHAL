#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Outbox.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The peer of a packet that waits at the top of an addressed stack: a concurrent stack's staged packet and a bulk packet that a block
// below its producer refused as busy carry the peer they were made for. A chain without an address stores no peer byte. The
// expectations are the address header of section 3.1: width 1, no count and no broadcast, so dst then src.

inline uint32 stagedNowUs = 0;


uint32 StagedClock() {
	return stagedNowUs;
}


void StagedReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


void PlainReceive(const VUB::Meta&, std::span<const uint8>) {
}


// A packet link that keeps the packets it takes with their bytes.
struct StageSink {
	static constexpr VUB::LinkTraits traits = VUB::LinkTraits().Framed().MaxPacket(32).FullDuplex();


	ResultStatus Send(std::span<const uint8> packet) {
		if (count < packets.size()) {
			lengths[count] = packet.size();
			for (std::size_t index = 0; index < packet.size() && index < packets[count].size(); index++) {
				packets[count][index] = packet[index];
			}
		}

		count++;
		return ResultStatus::ok;
	}


	std::array<std::array<uint8, 32>, 4> packets{};
	std::array<std::size_t, 4> lengths{};
	std::size_t count = 0;
};


// A bulk layer of a chain without an address block, for the zero-byte checks.
struct MetaBulk {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x53544730;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = true;


	Result<std::size_t> Add(const VUB::Meta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}


	Result<VUB::Taken> Take(const VUB::Meta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}


	void Process(uint32, const VUB::Outbox&) {
	}


	Result<std::size_t> Next(VUB::Meta&, std::span<uint8>) {
		return ResultStatus::noDataAvailable;
	}
};


using PlainStagedStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Concurrent().StageQueue(4)
		.Link<StageSink>()
		.MaxPayload(8)
		.OnReceive<&PlainReceive>()
		.Clock<&StagedClock>();
}>;


using PlainPullStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<MetaBulk>()
		.Link<StageSink>()
		.MaxPayload(8)
		.OnReceive<&PlainReceive>()
		.Clock<&StagedClock>();
}>;


static_assert(PlainStagedStack::stagedPeerBytes == 0);
static_assert(PlainStagedStack::pulledPeerBytes == 0);
static_assert(PlainPullStack::stagedPeerBytes == 0);
static_assert(PlainPullStack::pulledPeerBytes == 0);


// A concurrent addressed stack: its Send stages the payload and the peer, and Process sends it to the peer's entry.
using StagedStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Concurrent().StageQueue(4)
		.Address<VUB::Address<1, 4>>()
		.Link<StageSink>()
		.MaxPayload(8)
		.OnReceive<&StagedReceive>()
		.Clock<&StagedClock>();
}>;


static_assert(StagedStack::stagedPeerBytes == 4);
static_assert(StagedStack::pulledPeerBytes == 0);


VUB::AddressMeta PeerMeta(uint8 peer) {
	VUB::AddressMeta meta{};
	meta.peer = peer;
	return meta;
}


// A staged send to peer 1 reaches the address of entry 1, not entry 0: the peer byte crossed the staging ring.
void TestStagedSendKeepsItsPeer() {
	StageSink sink;
	StagedStack stack(sink);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x02}}).IsOk());
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());

	const std::array<uint8, 1> payload{0x5A};
	SIM_EXPECT(stack.Send(payload, PeerMeta(1)) == ResultStatus::ok);
	stack.Process();
	SIM_EXPECT(sink.count == 1);
	SIM_EXPECT(sink.lengths[0] == 3);
	SIM_EXPECT(sink.packets[0][0] == 0x03);
	SIM_EXPECT(sink.packets[0][1] == 0x01);
	SIM_EXPECT(sink.packets[0][2] == 0x5A);
}


// Two staged packets to different peers keep their own peer, in the order they were staged: the peer ring advances with the staging queue.
void TestStagedSendsKeepTheirPeersInOrder() {
	StageSink sink;
	StagedStack stack(sink);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x02}}).IsOk());
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());

	const std::array<uint8, 1> firstPayload{0x11};
	const std::array<uint8, 1> secondPayload{0x22};
	SIM_EXPECT(stack.Send(firstPayload, PeerMeta(1)) == ResultStatus::ok);
	SIM_EXPECT(stack.Send(secondPayload, PeerMeta(0)) == ResultStatus::ok);
	stack.Process();
	stack.Process();
	stack.Process();
	SIM_EXPECT(sink.count == 2);
	SIM_EXPECT(sink.packets[0][0] == 0x03);
	SIM_EXPECT(sink.packets[0][2] == 0x11);
	SIM_EXPECT(sink.packets[1][0] == 0x02);
	SIM_EXPECT(sink.packets[1][2] == 0x22);
}


// A layer that makes one bulk packet for peer 1, then has no data.
inline std::size_t bulkPeerLeft = 0;


struct BulkPeer {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x53544731;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = true;
	static constexpr bool perPeer = true;


	void ResetPeer(uint8) {
	}


	Result<std::size_t> Add(const VUB::AddressMeta&, std::span<const uint8> in, std::span<uint8> out) {
		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}


	Result<VUB::Taken> Take(const VUB::AddressMeta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}


	void Process(uint32, const VUB::OutboxOf<VUB::AddressMeta>&) {
	}


	Result<std::size_t> Next(VUB::AddressMeta& meta, std::span<uint8> out) {
		if (bulkPeerLeft == 0) {
			return ResultStatus::noDataAvailable;
		}

		bulkPeerLeft--;
		meta.peer = 1;
		if (out.size() < 1) {
			return ResultStatus::invalidParameter;
		}

		out[0] = 0x77;
		return 1;
	}
};


// A layer below the producer that refuses its first packet as busy, then takes the next one.
inline std::size_t bulkBusyLeft = 0;


struct BulkRefusing {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x53544732;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool perPeer = true;


	void ResetPeer(uint8) {
	}


	Result<std::size_t> Add(const VUB::AddressMeta&, std::span<const uint8> in, std::span<uint8> out) {
		if (bulkBusyLeft > 0) {
			bulkBusyLeft--;
			return ResultStatus::busy;
		}

		if (out.size() < in.size()) {
			return ResultStatus::invalidParameter;
		}

		for (std::size_t index = 0; index < in.size(); index++) {
			out[index] = in[index];
		}

		return in.size();
	}


	Result<VUB::Taken> Take(const VUB::AddressMeta&, std::span<const uint8>) {
		return VUB::Taken{0, true};
	}


	void Process(uint32, const VUB::OutboxOf<VUB::AddressMeta>&) {
	}
};


using PullStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<BulkPeer>()
		.Layer<BulkRefusing>()
		.Address<VUB::Address<1, 4>>()
		.Link<StageSink>()
		.MaxPayload(8)
		.OnReceive<&StagedReceive>()
		.Clock<&StagedClock>();
}>;


static_assert(PullStack::pulledPeerBytes == 1);
static_assert(PullStack::stagedPeerBytes == 0);


// A bulk packet for peer 1 that the block below refuses as busy waits in the pulled slot with its peer, and reaches peer 1 when it is
// offered again.
void TestPulledPacketKeepsItsPeer() {
	bulkPeerLeft = 1;
	bulkBusyLeft = 1;
	StageSink sink;
	PullStack stack(sink);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x02}}).IsOk());
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());

	stack.Process();
	SIM_EXPECT(sink.count == 0);
	stack.Process();
	stack.Process();
	SIM_EXPECT(sink.count == 1);
	SIM_EXPECT(sink.lengths[0] == 3);
	SIM_EXPECT(sink.packets[0][0] == 0x03);
	SIM_EXPECT(sink.packets[0][1] == 0x01);
	SIM_EXPECT(sink.packets[0][2] == 0x77);
}


int main() {
	TestStagedSendKeepsItsPeer();
	TestStagedSendsKeepTheirPeersInOrder();
	TestPulledPacketKeepsItsPeer();
	return SimFinish("TestVubStagedPeer");
}
