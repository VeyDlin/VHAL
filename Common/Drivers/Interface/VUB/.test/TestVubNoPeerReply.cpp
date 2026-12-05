#include "Chains.h"
#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Address/Values.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Requests.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A broadcast request from a source that is not in the peer table: the responder has no address for its answer, so the stack drops the
// reply and counts it in Drops().replyNoPeer. A source in the table is answered and nothing is counted.

enum class ReplyCommand : uint8 {
	one = 0x10
};


using ReplyCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<ReplyCommand::one>()
			.Fire();
}>;


void ReplyReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


using ReplyResponder = VUB::RequestsOf<ReplyCommands, VUB::Handlers<>, VUB::RequestsOptions{.tickets = 1, .answerPing = true,
	.answerPadding = 16}, VUB::AddressMeta>;


using ReplyStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Layer<ReplyResponder>().Tickets(1).AnswerPing(16)
		.Address<VUB::Address<1, 4, true, true, false, false, 8>>()
		.Link<PacketEnd>()
		.MaxPayload(32)
		.OnReceive<&ReplyReceive>()
		.Clock<&TestClock>();
}>;


struct ReplySink {
	std::array<std::array<uint8, 64>, 4> packets{};
	std::array<std::size_t, 4> lengths{};
	std::size_t count = 0;


	void FeedPacket(std::span<const uint8> packet) {
		if (count < packets.size()) {
			lengths[count] = packet.size();
			for (std::size_t index = 0; index < packet.size() && index < packets[count].size(); index++) {
				packets[count][index] = packet[index];
			}
		}

		count++;
	}
};


// A broadcast ping request: flags 0, count 8, destination all ones, source 0x09; number 5, tag 1, stamp 0x11223344, start count 8.
std::array<uint8, 14> BroadcastPing() {
	return {0x00, 0x08, 0xFF, 0x09, 0x01, 0xF0, 0x05, 0x00, 0x01, 0x44, 0x33, 0x22, 0x11, 0x08};
}


// The unknown source: the reply is dropped and counted; nothing reaches the line and no other drop moves.
void TestUnknownSourceReplyIsDroppedAndCounted() {
	PacketLine line(VUB::Faults{});
	ReplyStack responder(line.a);
	SIM_EXPECT(responder.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	const std::array<uint8, 14> request = BroadcastPing();
	responder.FeedPacket(std::span<const uint8>(request.data(), request.size()));
	responder.Process();
	ReplySink sink;
	line.DeliverToB(sink);
	SIM_EXPECT(sink.count == 0);
	SIM_EXPECT(responder.Drops().replyNoPeer == 1);
	SIM_EXPECT(responder.Drops().layerError == 0);
}


// The same request from a known source: the responder answers to its entry and counts no no-peer reply.
void TestKnownSourceReplyIsSent() {
	PacketLine line(VUB::Faults{});
	ReplyStack responder(line.a);
	SIM_EXPECT(responder.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(responder.Peers().Add(VUB::Node<1>{{0x09}}).IsOk());
	const std::array<uint8, 14> request = BroadcastPing();
	responder.FeedPacket(std::span<const uint8>(request.data(), request.size()));
	responder.Process();
	ReplySink sink;
	line.DeliverToB(sink);
	SIM_EXPECT(sink.count == 1);
	SIM_EXPECT(responder.Drops().replyNoPeer == 0);
	SIM_EXPECT(sink.packets[0][2] == 0x09);
}


int main() {
	TestUnknownSourceReplyIsDroppedAndCounted();
	TestKnownSourceReplyIsSent();
	return SimFinish("TestVubNoPeerReply");
}
