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
#include <type_traits>


// The ping on a chain whose address block carries the count (the Ttl kind). The requester writes its start count after the stamp; the
// responder reads the count the packet arrived with from the address block and puts TtlStart - that count in the reply. A chain whose
// block has no count keeps the old request and reply bytes and the AddressMeta type.

enum class TtlCommand : uint8 {
	one = 0x10
};


using TtlCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<TtlCommand::one>()
			.Fire();
}>;


void TtlReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


void PlainReceive(const VUB::AddressMeta&, std::span<const uint8>) {
}


// A responder with a Ttl address (TtlStart 8), one ticket, and the ping answer.
using TtlResponder = VUB::RequestsOf<TtlCommands, VUB::Handlers<>, VUB::RequestsOptions{.tickets = 1, .answerPing = true, .answerPadding = 16},
	VUB::AddressMeta>;


using TtlResponderStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<TtlResponder>().Tickets(1).AnswerPing(16)
		.Address<VUB::Address<1, 4, true, false, false, false, 8>>()
		.Link<PacketEnd>()
		.MaxPayload(32)
		.OnReceive<&TtlReceive>()
		.Clock<&TestClock>();
}>;


// A requester with the same Ttl address (TtlStart 8), one slot, and the ping.
using TtlRequester = VUB::RequestsOf<TtlCommands, VUB::Handlers<>, VUB::RequestsOptions{.open = 1, .ping = true, .pingPadding = 16},
	VUB::AddressMeta>;


using TtlRequesterStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<TtlRequester>().Open(1).Ping(16)
		.Address<VUB::Address<1, 4, true, false, false, false, 8>>()
		.Link<PacketEnd>()
		.MaxPayload(32)
		.OnReceive<&TtlReceive>()
		.Clock<&TestClock>();
}>;


using PlainRequester = VUB::RequestsOf<TtlCommands, VUB::Handlers<>, VUB::RequestsOptions{.open = 1, .ping = true, .pingPadding = 16},
	VUB::AddressMeta>;


using PlainRequesterStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<PlainRequester>().Open(1).Ping(16)
		.Address<VUB::Address<1, 4>>()
		.Link<PacketEnd>()
		.MaxPayload(32)
		.OnReceive<&PlainReceive>()
		.Clock<&TestClock>();
}>;


static_assert(TtlResponderStack::addressHasTtl);
static_assert(TtlRequesterStack::addressHasTtl);
static_assert(!PlainRequesterStack::addressHasTtl);
static_assert(std::is_same_v<TtlRequesterStack::MetaType, VUB::AddressMeta>);
static_assert(std::is_same_v<PlainRequesterStack::MetaType, VUB::AddressMeta>);


// The packets a link took, with their bytes.
struct PacketSink {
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


// A ping request fed to the responder: count 6, destination 0x01, source 0x02, number 5, tag 1, stamp 0x11223344, start count 8.
std::array<uint8, 13> FedPing() {
	return {0x06, 0x01, 0x02, 0x01, 0xF0, 0x05, 0x00, 0x01, 0x44, 0x33, 0x22, 0x11, 0x08};
}


// The responder puts TtlStart - the arrived count in the reply's hop byte: 8 - 6 = 2. The request's start count is after the stamp;
// the reply's hop byte is at the same offset in its body.
void TestPingReplyCarriesTheHops() {
	PacketLine line(VUB::Faults{});
	TtlResponderStack responder(line.a);
	SIM_EXPECT(responder.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(responder.Peers().Add(VUB::Node<1>{{0x02}}).IsOk());
	const std::array<uint8, 13> request = FedPing();
	responder.FeedPacket(std::span<const uint8>(request.data(), request.size()));
	responder.Process();
	PacketSink sink;
	line.DeliverToB(sink);
	SIM_EXPECT(sink.count == 1);
	SIM_EXPECT(sink.lengths[0] == 14);
	SIM_EXPECT(sink.packets[0][0] == 0x08);
	SIM_EXPECT(sink.packets[0][1] == 0x02);
	SIM_EXPECT(sink.packets[0][2] == 0x01);
	SIM_EXPECT(sink.packets[0][3] == 0x03);
	SIM_EXPECT(sink.packets[0][13] == 0x02);
}


void OnPing(ResultStatus, uint32) {
}


// The requester writes its start count after the stamp: a Ttl address with TtlStart 8 sends the byte 8.
void TestPingRequestCarriesTheStartCount() {
	PacketLine line(VUB::Faults{});
	TtlRequesterStack requester(line.a);
	SIM_EXPECT(requester.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(requester.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());
	requester.Requests().SetSession(1);
	SIM_EXPECT(requester.Requests().template Ping<&OnPing>(0) == ResultStatus::ok);
	requester.Process();
	PacketSink sink;
	line.DeliverToB(sink);
	SIM_EXPECT(sink.count == 1);
	SIM_EXPECT(sink.lengths[0] == 13);
	SIM_EXPECT(sink.packets[0][0] == 0x08);
	SIM_EXPECT(sink.packets[0][3] == 0x01);
	SIM_EXPECT(sink.packets[0][4] == 0xF0);
	SIM_EXPECT(sink.packets[0][12] == 0x08);
}


// The same request on a chain whose block has no count keeps the old body: stamp and padding only, no start byte.
void TestPingWithoutTtlHasNoStartCount() {
	PacketLine line(VUB::Faults{});
	PlainRequesterStack requester(line.a);
	SIM_EXPECT(requester.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(requester.Peers().Add(VUB::Node<1>{{0x03}}).IsOk());
	requester.Requests().SetSession(1);
	SIM_EXPECT(requester.Requests().template Ping<&OnPing>(0) == ResultStatus::ok);
	requester.Process();
	PacketSink sink;
	line.DeliverToB(sink);
	SIM_EXPECT(sink.count == 1);
	SIM_EXPECT(sink.lengths[0] == 11);
	SIM_EXPECT(sink.packets[0][10] == 0x00);
}


int main() {
	TestPingReplyCarriesTheHops();
	TestPingRequestCarriesTheStartCount();
	TestPingWithoutTtlHasNoStartCount();
	return SimFinish("TestVubTtlPing");
}
