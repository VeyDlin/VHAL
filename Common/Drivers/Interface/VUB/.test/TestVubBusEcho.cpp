#include "Chains.h"
#include "Doubles.h"
#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Drivers/Interface/VUB/TestKit/BusLine.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A gateway with a half-duplex bus port and a full-duplex UART port. Every node on the bus hears every frame, its own included, so the
// bus hop drops the echo of the frame it has just sent; it starts no new frame until the echo has come back or its turnaround time has
// passed (design 3.2 row 1, 4.3, item C).


// The bus of the test: two nodes, the gateway and a peer. The gateway is node 0.
using Bus = VUB::BusLine<2, 512>;


// The link of the gateway's bus port: its writes go onto the shared line, and every node hears them, the writer included.
template<typename Line, std::size_t MaxPacket = 64>
class BusEnd {
public:
	static constexpr VUB::LinkTraits traits =
		VUB::LinkTraits().MaxPacket(MaxPacket).HalfDuplex().Starts(VUB::Initiator::Either);


	explicit BusEnd(Line& lineObject) : line(&lineObject) {
	}


	Result<std::size_t> Write(std::span<const uint8> bytes) {
		line->Write(bytes);
		return bytes.size();
	}


private:
	Line* line;
};


// The handler of the gateway.
inline uint32 busDelivered = 0;
inline uint8 busLastPeer = 255;
inline uint8 busLastPayload = 0;


void BusReceive(const VUB::AddressMeta& meta, std::span<const uint8> payload) {
	busDelivered++;
	busLastPeer = meta.peer;
	busLastPayload = payload.empty() ? 0 : payload[0];
}


// The gateway: an addressed chain with a count, broadcast, forwarding and learning, a route table, a bus port and a UART port.
using BusGatewayStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Routes(4)
		.Port<+[] {
			return VUB::Hop().SendQueue(2).TurnaroundUs(500).Framing<FlagFraming>().Link<BusEnd<Bus>>();
		}>()
		.Port<+[] {
			return VUB::Hop().Framing<FlagFraming>().Link<StreamEnd>();
		}>()
		.MaxPayload(16)
		.OnReceive<&BusReceive>()
		.Clock<&TestClock>();
}>;


// Feeds the bytes of one line to one port of the stack.
template<typename StackType, std::size_t Port>
struct PortFeed {
	StackType& stack;


	void Feed(uint8 byte) {
		stack.template Feed<Port>(byte);
	}
};


// The bytes of a line end, in the order they arrived.
struct ByteSink {
	std::array<uint8, 256> bytes{};
	std::size_t count = 0;


	void Feed(uint8 byte) {
		if (count < bytes.size()) {
			bytes[count] = byte;
		}

		count++;
	}
};


bool BytesAre(const ByteSink& sink, std::span<const uint8> expected) {
	if (sink.count != expected.size()) {
		return false;
	}

	for (std::size_t index = 0; index < expected.size(); index++) {
		if (sink.bytes[index] != expected[index]) {
			return false;
		}
	}

	return true;
}


// The frame of an Address-level packet, as the peer writes it: the test double's documented frame format.
std::size_t FrameOf(std::span<const uint8> packet, std::array<uint8, 64>& out) {
	FlagFraming framing;
	Result<std::size_t> length = framing.Frame(VUB::Meta{}, packet, std::span<uint8>(out));
	return length.IsOk() ? length.Value() : 0;
}


void ResetBusState() {
	ResetTestState();
	busDelivered = 0;
	busLastPeer = 255;
	busLastPayload = 0;
}


// The gateway sends an own packet, which goes out on the bus and on the UART. The bus returns the gateway's own frame to it. The hop
// drops it before the address block: nothing is delivered, and nothing is counted (an echo is expected on a bus).
void TestOwnFrameEchoIsIgnored() {
	ResetBusState();
	Bus bus(VUB::Faults{});
	BusEnd<Bus> busEnd(bus);
	StreamLine uart(VUB::Faults{});
	BusGatewayStack stack(busEnd, uart.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());

	testNowUs = 1000;
	bus.SetNow(testNowUs);
	uart.SetNow(testNowUs);
	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0x11};
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();

	// The peer on the bus hears the frame, and so does the gateway's own inbox.
	ByteSink peer;
	bus.Deliver(1, peer);
	SIM_EXPECT(peer.count > 0);

	PortFeed<BusGatewayStack, 0> feed{stack};
	bus.SetNow(testNowUs);
	bus.Deliver(0, feed);
	testNowUs = 1100;
	stack.Process();

	SIM_EXPECT(busDelivered == 0);
	SIM_EXPECT(stack.Drops().layerError == 0);
	SIM_EXPECT(stack.Drops().framingError == 0);
	SIM_EXPECT(stack.Drops().transformError == 0);
}


// A frame from the bus peer, for an address this node does not know, is decoded on the bus hop and forwarded to the UART: the UART end
// sees the same packet with its count lowered.
void TestBusFrameIsForwardedToTheUart() {
	ResetBusState();
	Bus bus(VUB::Faults{});
	BusEnd<Bus> busEnd(bus);
	StreamLine uart(VUB::Faults{});
	BusGatewayStack stack(busEnd, uart.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	testNowUs = 1000;
	bus.SetNow(testNowUs);
	uart.SetNow(testNowUs);
	const std::array<uint8, 5> forwardPacket{0x00, 0x04, 0x07, 0x02, 0xC3};
	std::array<uint8, 64> frame{};
	std::size_t frameLength = FrameOf(forwardPacket, frame);
	bus.Write(std::span<const uint8>(frame.data(), frameLength));

	PortFeed<BusGatewayStack, 0> feed{stack};
	bus.Deliver(0, feed);
	stack.Process();

	ByteSink atUart;
	uart.DeliverToB(atUart);
	const std::array<uint8, 5> forwarded{0x00, 0x03, 0x07, 0x02, 0xC3};
	std::array<uint8, 64> expected{};
	std::size_t expectedLength = FrameOf(forwarded, expected);
	SIM_EXPECT(BytesAre(atUart, std::span<const uint8>(expected.data(), expectedLength)));
	SIM_EXPECT(busDelivered == 0);
}


// A frame from the UART peer, for an address this node does not know, is forwarded to the bus. The forwarded copy comes back to the
// gateway as an echo, and the bus hop drops it: it is not delivered and not forwarded to the UART again.
void TestUartFrameIsForwardedToTheBusAndItsEchoIsIgnored() {
	ResetBusState();
	Bus bus(VUB::Faults{});
	BusEnd<Bus> busEnd(bus);
	StreamLine uart(VUB::Faults{});
	BusGatewayStack stack(busEnd, uart.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	testNowUs = 1000;
	bus.SetNow(testNowUs);
	uart.SetNow(testNowUs);
	const std::array<uint8, 5> forwardPacket{0x00, 0x04, 0x07, 0x03, 0xD4};
	std::array<uint8, 64> frame{};
	std::size_t frameLength = FrameOf(forwardPacket, frame);
	uart.toA.Push(std::span<const uint8>(frame.data(), frameLength));

	PortFeed<BusGatewayStack, 1> fromUart{stack};
	uart.DeliverToA(fromUart);
	stack.Process();

	// The forwarded copy reaches the bus peer and the gateway's own inbox.
	ByteSink peer;
	bus.Deliver(1, peer);
	SIM_EXPECT(peer.count > 0);

	PortFeed<BusGatewayStack, 0> fromBus{stack};
	bus.SetNow(testNowUs);
	bus.Deliver(0, fromBus);
	testNowUs = 1100;
	stack.Process();

	SIM_EXPECT(busDelivered == 0);
	SIM_EXPECT(stack.Drops().layerError == 0);
	ByteSink atUart;
	uart.DeliverToB(atUart);
	SIM_EXPECT(atUart.count == 0);
}


// Learns the route to 0x05 on the bus: the peer's own frame to this node arrives on the bus port.
void LearnPeerOnTheBus(BusGatewayStack& stack, Bus& bus) {
	const std::array<uint8, 5> fromPeer{0x00, 0x04, 0x01, 0x05, 0xA1};
	std::array<uint8, 64> frame{};
	std::size_t frameLength = FrameOf(fromPeer, frame);
	bus.SetNow(testNowUs);
	bus.Write(std::span<const uint8>(frame.data(), frameLength));
	PortFeed<BusGatewayStack, 0> feed{stack};
	bus.Deliver(0, feed);
	// The peer hears its own write too; take it out of its inbox so the test sees only the frames the gateway sends later.
	ByteSink peerOwn;
	bus.Deliver(1, peerOwn);
	stack.Process();
}


// The first of two queued frames goes out; the second stays in the queue until the first frame's echo comes back, which it does inside
// the turnaround time. Then the second frame goes out.
void TestBackToBackSendWaitsForTheEcho() {
	ResetBusState();
	Bus bus(VUB::Faults{});
	BusEnd<Bus> busEnd(bus);
	StreamLine uart(VUB::Faults{});
	BusGatewayStack stack(busEnd, uart.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());

	testNowUs = 1000;
	LearnPeerOnTheBus(stack, bus);
	SIM_EXPECT(busDelivered == 1);
	SIM_EXPECT(busLastPeer == 0);
	SIM_EXPECT(busLastPayload == 0xA1);

	// Both packets are queued before a frame starts, so the hop has two frames to send.
	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> first{0x11};
	const std::array<uint8, 1> second{0x22};
	SIM_EXPECT(stack.Send(first, meta) == ResultStatus::ok);
	SIM_EXPECT(stack.Send(second, meta) == ResultStatus::ok);
	stack.Process();

	ByteSink afterFirst;
	bus.Deliver(1, afterFirst);
	const std::array<uint8, 5> firstPacket{0x00, 0x04, 0x05, 0x01, 0x11};
	std::array<uint8, 64> firstFrame{};
	std::size_t firstLength = FrameOf(firstPacket, firstFrame);
	SIM_EXPECT(BytesAre(afterFirst, std::span<const uint8>(firstFrame.data(), firstLength)));

	// The echo comes back 100 us later, inside the turnaround of 500 us: the second frame may go.
	testNowUs = 1100;
	PortFeed<BusGatewayStack, 0> feed{stack};
	bus.SetNow(testNowUs);
	bus.Deliver(0, feed);
	stack.Process();

	ByteSink afterSecond;
	bus.Deliver(1, afterSecond);
	const std::array<uint8, 5> secondPacket{0x00, 0x04, 0x05, 0x01, 0x22};
	std::array<uint8, 64> secondFrame{};
	std::size_t secondLength = FrameOf(secondPacket, secondFrame);
	SIM_EXPECT(BytesAre(afterSecond, std::span<const uint8>(secondFrame.data(), secondLength)));
	SIM_EXPECT(busDelivered == 1);
	SIM_EXPECT(stack.Drops().layerError == 0);
}


// With no echo, the second queued frame waits for the turnaround time: before it has passed, nothing goes out; at it, the next frame
// goes out, and the timeout is not counted.
void TestTurnaroundTimeoutReleasesTheNextFrame() {
	ResetBusState();
	Bus bus(VUB::Faults{});
	BusEnd<Bus> busEnd(bus);
	StreamLine uart(VUB::Faults{});
	BusGatewayStack stack(busEnd, uart.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());

	testNowUs = 1000;
	LearnPeerOnTheBus(stack, bus);

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> first{0x11};
	const std::array<uint8, 1> second{0x22};
	SIM_EXPECT(stack.Send(first, meta) == ResultStatus::ok);
	SIM_EXPECT(stack.Send(second, meta) == ResultStatus::ok);
	stack.Process();
	ByteSink afterFirst;
	bus.Deliver(1, afterFirst);
	SIM_EXPECT(afterFirst.count > 0);

	// 400 us after the first frame: the turnaround of 500 us has not passed, and no echo came: nothing goes out.
	testNowUs = 1400;
	stack.Process();
	ByteSink beforeTimeout;
	bus.Deliver(1, beforeTimeout);
	SIM_EXPECT(beforeTimeout.count == 0);

	// At the turnaround time, the second frame goes out.
	testNowUs = 1500;
	stack.Process();
	ByteSink afterTimeout;
	bus.Deliver(1, afterTimeout);
	const std::array<uint8, 5> secondPacket{0x00, 0x04, 0x05, 0x01, 0x22};
	std::array<uint8, 64> secondFrame{};
	std::size_t secondLength = FrameOf(secondPacket, secondFrame);
	SIM_EXPECT(BytesAre(afterTimeout, std::span<const uint8>(secondFrame.data(), secondLength)));
	SIM_EXPECT(stack.Drops().layerError == 0);
}


int main() {
	TestOwnFrameEchoIsIgnored();
	TestBusFrameIsForwardedToTheUart();
	TestUartFrameIsForwardedToTheBusAndItsEchoIsIgnored();
	TestBackToBackSendWaitsForTheEcho();
	TestTurnaroundTimeoutReleasesTheNextFrame();
	return SimFinish("TestVubBusEcho");
}
