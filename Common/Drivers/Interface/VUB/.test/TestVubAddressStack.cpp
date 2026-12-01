#include "Chains.h"
#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Outbox.h>
#include <Drivers/Interface/VUB/Requests.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The stack of a chain with an address block (stage 4). A freed peer index reaches every layer that keeps state per peer (C-25): the
// probe layer below records each ResetPeer call, so the test sees the hook from the stack, with the index that was freed. The send and
// the receive run through the block: a packet leaves with its destination and own address, and a packet arrives with its sender's peer.


inline int addrProbeResets = 0;
inline uint8 addrProbeLastPeer = 255;


struct AddrProbeLayer {
	static constexpr std::size_t header = 0;
	static constexpr uint32 fingerprint = 0x50524F42;
	static constexpr bool usesTime = false;
	static constexpr bool makesBulk = false;
	static constexpr bool perPeer = true;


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


	// The stack gives the outbox of its meta type: an addressed chain gives OutboxOf<AddressMeta>, and the concept takes a CountingOutbox.
	template<typename OutboxType>
	void Process(uint32, const OutboxType&) {
	}


	void ResetPeer(uint8 peer) {
		addrProbeResets++;
		addrProbeLastPeer = peer;
	}
};


// A peer with no packet for 60 seconds is freed by Expire, which the stack calls in Process.
using AddrIdleBlock = VUB::Address<1, 2, false, false, false, false, 0, 60000>;


// The receive handler of a chain with an address block takes the AddressMeta, so the peer of the sender reaches it.
inline VUB::AddressMeta addrReceivedMeta;
inline uint32 addrReceivedCount = 0;
inline std::array<uint8, 8> addrReceivedPayload{};
inline std::size_t addrReceivedLength = 0;


void AddrCountingReceive(const VUB::AddressMeta& meta, std::span<const uint8> payload) {
	addrReceivedMeta = meta;
	addrReceivedCount++;
	addrReceivedLength = payload.size();
	for (std::size_t index = 0; index < payload.size() && index < addrReceivedPayload.size(); index++) {
		addrReceivedPayload[index] = payload[index];
	}
}


using AddrProbeStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Layer<AddrProbeLayer>()
		.Address<AddrIdleBlock>()
		.Link<ReportingPacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&AddrCountingReceive>()
		.Clock<&TestClock>();
}>;


void ResetAddrState() {
	ResetTestState();
	addrProbeResets = 0;
	addrProbeLastPeer = 255;
	addrReceivedCount = 0;
	addrReceivedLength = 0;
	addrReceivedMeta = VUB::AddressMeta{};
}


// Removing a peer by its reference frees its index, and the probe layer is told which index it was.
void TestForgetResetsTheFreedIndex() {
	ResetAddrState();
	ReportingPacketLine line(VUB::Faults{});
	AddrProbeStack stack(line.a);
	Result<VUB::PeerRef<1>> added = stack.Peers().Add(VUB::Node<1>{{0x02}});
	SIM_EXPECT(added.IsOk());
	SIM_EXPECT(addrProbeResets == 0);
	SIM_EXPECT(stack.Peers().Forget(added.Value()) == ResultStatus::ok);
	SIM_EXPECT(addrProbeResets == 1);
	SIM_EXPECT(addrProbeLastPeer == added.Value().index);
}


// A peer that stays silent is expired by the Process that finds it idle, and the index is reset at that call.
void TestExpiryResetsTheFreedIndex() {
	ResetAddrState();
	ReportingPacketLine line(VUB::Faults{});
	AddrProbeStack stack(line.a);
	Result<VUB::PeerRef<1>> added = stack.Peers().Add(VUB::Node<1>{{0x02}});
	SIM_EXPECT(added.IsOk());
	testNowUs = 0;
	stack.Process();
	SIM_EXPECT(addrProbeResets == 0);
	testNowUs = 60001000;
	stack.Process();
	SIM_EXPECT(addrProbeResets == 1);
	SIM_EXPECT(addrProbeLastPeer == added.Value().index);
}


// The far end of a packet line keeps the first packet it is given, so the test can read its bytes.
struct AddrPacketSink {
	std::array<uint8, 16> first{};
	std::size_t firstLength = 0;
	std::size_t packetCount = 0;


	void Feed(uint8) {
	}


	void FeedPacket(std::span<const uint8> packet) {
		if (packetCount == 0) {
			firstLength = packet.size();
			for (std::size_t index = 0; index < packet.size() && index < first.size(); index++) {
				first[index] = packet[index];
			}
		}

		packetCount++;
	}
};


// A packet to peer 2 (table index 1) leaves with the destination byte first, then the own address, then the payload: 0x02, 0x01, 0xAA.
void TestSendWritesDestinationThenOwnAddress() {
	ResetAddrState();
	ReportingPacketLine line(VUB::Faults{});
	AddrProbeStack stack(line.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());
	Result<VUB::PeerRef<1>> far = stack.Peers().Add(VUB::Node<1>{{0x02}});
	SIM_EXPECT(far.IsOk());
	SIM_EXPECT(far.Value().index == 1);
	VUB::AddressMeta meta;
	meta.peer = far.Value().index;
	const std::array<uint8, 1> payload{0xAA};
	// The line reports its state at SetNow, and the first Process reads it. A packet link without a send queue sends at once, so the test
	// gives the line end a round of packets first (the end accepts no more than the round holds).
	testNowUs = 0;
	line.SetNow(0);
	stack.Process();
	line.a.StartRound(4);
	SIM_EXPECT(stack.LayerOutbox<0>().Send(payload, meta) == ResultStatus::ok);
	stack.Process();
	AddrPacketSink sink;
	line.DeliverToB(sink);
	SIM_EXPECT(sink.packetCount == 1);
	SIM_EXPECT(sink.firstLength == 3);
	SIM_EXPECT(sink.first[0] == 0x02);
	SIM_EXPECT(sink.first[1] == 0x01);
	SIM_EXPECT(sink.first[2] == 0xAA);
}


// A packet to this node (destination 0x01) from peer 0x02 (table index 1) reaches the handler with peer 1, reach own and the payload.
// A packet to another address is not for this node: it is refused and counted, and the handler is not called.
void TestReceiveHandsTheSenderPeerToTheHandler() {
	ResetAddrState();
	ReportingPacketLine line(VUB::Faults{});
	AddrProbeStack stack(line.b);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x02}}).IsOk());
	line.a.StartRound(4);
	const std::array<uint8, 3> toOwn{0x01, 0x02, 0x55};
	SIM_EXPECT(line.a.Send(toOwn) == ResultStatus::ok);
	const std::array<uint8, 3> toOther{0x09, 0x02, 0x66};
	SIM_EXPECT(line.a.Send(toOther) == ResultStatus::ok);
	testNowUs = 1000;
	line.DeliverToB(stack);
	stack.Process();
	SIM_EXPECT(addrReceivedCount == 1);
	SIM_EXPECT(addrReceivedMeta.peer == 1);
	SIM_EXPECT(addrReceivedMeta.reach == VUB::Reach::own);
	SIM_EXPECT(addrReceivedLength == 1);
	SIM_EXPECT(addrReceivedPayload[0] == 0x55);
	SIM_EXPECT(stack.Drops().layerError == 1);
}


// The requests of the late-final test: one request command, with a reply.
enum class LateCommand : uint8 {
	start = 0x12
};


enum class LateStatus : uint8 {
	done = 0
};


using LateCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<LateCommand::start>()
			.Reply<LateStatus>()
			.ReplyTimeoutMs(5000);
}>;


// The requests layer of the chain: its meta is the chain's AddressMeta. With no Reliable below, it has no session until it is given one.
using LateRequests = VUB::RequestsOf<LateCommands, VUB::Handlers<>, VUB::RequestsOptions{}, VUB::AddressMeta>;


using LateStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Layer<LateRequests>().Open(2)
		.Address<AddrIdleBlock>()
		.Link<ReportingPacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&AddrCountingReceive>()
		.Clock<&TestClock>();
}>;


inline std::size_t lateFinals = 0;
inline ResultStatus lateResult = ResultStatus::ok;


void OnLateFinal(const VUB::Final<LateStatus, VUB::NoBody>& reply) {
	lateFinals++;
	lateResult = reply.result;
}


// The request number and tag of the REQUEST in a packet that the far end was given: the address header is two bytes, then the request kind
// (0x01), the command id, the number (2 bytes) and the tag.
void ReadLateRequest(const AddrPacketSink& sink, uint16& number, uint8& tag) {
	number = static_cast<uint16>(sink.first[4] | (sink.first[5] << 8));
	tag = sink.first[6];
}


// A request to peer A is open when A is removed, and B takes A's index. A final from B that carries A's number and tag settles nothing,
// and A's request ended with noConnection when A was removed. A request that B sends after it is settled by B's own final.
void TestLateFinalFromTheNewPeerSettlesNothing() {
	ResetAddrState();
	testNowUs = 0;
	lateFinals = 0;
	lateResult = ResultStatus::ok;
	ReportingPacketLine line(VUB::Faults{});
	LateStack stack(line.a);
	stack.Find<LateRequests>().SetSession(1);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	Result<VUB::PeerRef<1>> peerA = stack.Peers().Add(VUB::Node<1>{{0x02}});
	SIM_EXPECT(peerA.IsOk());
	line.SetNow(0);
	stack.Process();

	line.a.StartRound(4);
	Result<VUB::RequestId> sentA = stack.Requests().Send<LateCommand::start, &OnLateFinal>(peerA.Value().index, VUB::NoBody{});
	SIM_EXPECT(sentA.IsOk());
	stack.Process();
	AddrPacketSink asked;
	line.DeliverToB(asked);
	SIM_EXPECT(asked.packetCount == 1);
	uint16 askedNumber = 0;
	uint8 askedTag = 0;
	ReadLateRequest(asked, askedNumber, askedTag);

	SIM_EXPECT(stack.Peers().Forget(peerA.Value()) == ResultStatus::ok);
	stack.Process();
	SIM_EXPECT(lateFinals == 1);
	SIM_EXPECT(lateResult == ResultStatus::noConnection);

	Result<VUB::PeerRef<1>> peerB = stack.Peers().Add(VUB::Node<1>{{0x03}});
	SIM_EXPECT(peerB.IsOk());
	SIM_EXPECT(peerB.Value().index == peerA.Value().index);

	// B's final, with A's number and tag, from B's address: the index is B's now, but no request is open for it.
	const std::array<uint8, 8> lateFinal{0x01, 0x03, 0x03, static_cast<uint8>(askedNumber & 0xFF), static_cast<uint8>(askedNumber >> 8),
		askedTag, 0x00, 0x00};
	line.b.StartRound(4);
	SIM_EXPECT(line.b.Send(lateFinal) == ResultStatus::ok);
	testNowUs = 1000;
	line.DeliverToA(stack);
	stack.Process();
	SIM_EXPECT(lateFinals == 1);

	// A new request to B is settled by B's own final.
	line.a.StartRound(4);
	Result<VUB::RequestId> sentB = stack.Requests().Send<LateCommand::start, &OnLateFinal>(peerB.Value().index, VUB::NoBody{});
	SIM_EXPECT(sentB.IsOk());
	stack.Process();
	AddrPacketSink fresh;
	line.DeliverToB(fresh);
	SIM_EXPECT(fresh.packetCount == 1);
	uint16 freshNumber = 0;
	uint8 freshTag = 0;
	ReadLateRequest(fresh, freshNumber, freshTag);
	const std::array<uint8, 8> freshFinal{0x01, 0x03, 0x03, static_cast<uint8>(freshNumber & 0xFF), static_cast<uint8>(freshNumber >> 8),
		freshTag, 0x00, 0x00};
	line.b.StartRound(4);
	SIM_EXPECT(line.b.Send(freshFinal) == ResultStatus::ok);
	testNowUs = 2000;
	line.DeliverToA(stack);
	stack.Process();
	SIM_EXPECT(lateFinals == 2);
	SIM_EXPECT(lateResult == ResultStatus::ok);
}


int main() {
	TestForgetResetsTheFreedIndex();
	TestExpiryResetsTheFreedIndex();
	TestSendWritesDestinationThenOwnAddress();
	TestReceiveHandsTheSenderPeerToTheHandler();
	TestLateFinalFromTheNewPeerSettlesNothing();
	return SimFinish("TestVubAddressStack");
}
