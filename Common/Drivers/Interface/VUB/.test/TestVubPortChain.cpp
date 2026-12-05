#include "Chains.h"
#include "Doubles.h"
#include "SimCheck.h"
#include <Drivers/Interface/VUB/Address/Address.h>
#include <Drivers/Interface/VUB/Blocks.h>
#include <Drivers/Interface/VUB/Meta.h>
#include <Drivers/Interface/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The hop chain of a port: its transforms encode a sent or a forwarded packet, and its framing frames it on a stream link; the receive
// side de-frames, decodes and then hands the Address-level packet to the address block. The ports keep their own chains, so one port's
// transform or framing never changes another port's bytes (design 2.3, 3.2, 4.3, 4.8).


// The handler of the addressed chains: it keeps the peer, the reach and the first payload byte of the last packet.
inline uint32 portChainDelivered = 0;
inline uint8 portChainLastPeer = 255;
inline uint8 portChainLastPayload = 0;


void PortChainReceive(const VUB::AddressMeta& meta, std::span<const uint8> payload) {
	portChainDelivered++;
	portChainLastPeer = meta.peer;
	portChainLastPayload = payload.empty() ? 0 : payload[0];
}


// A sink of a line end: it keeps the bytes of a stream line and the packets of a packet line, in the order they arrived.
struct ChainSink {
	static constexpr std::size_t PacketCapacity = 4;


	std::array<uint8, 64> bytes{};
	std::size_t byteCount = 0;
	std::array<std::array<uint8, 64>, PacketCapacity> packets{};
	std::array<std::size_t, PacketCapacity> packetLength{};
	std::size_t packetCount = 0;


	void Feed(uint8 byte) {
		if (byteCount < bytes.size()) {
			bytes[byteCount] = byte;
		}

		byteCount++;
	}


	void FeedPacket(std::span<const uint8> packet) {
		if (packetCount < PacketCapacity) {
			packetLength[packetCount] = packet.size();
			for (std::size_t index = 0; index < packet.size() && index < bytes.size(); index++) {
				packets[packetCount][index] = packet[index];
			}
		}

		packetCount++;
	}
};


// The sink that feeds one port of the stack under test.
template<typename StackType, std::size_t Port>
struct StackFeed {
	StackType& stack;


	void Feed(uint8 byte) {
		stack.template Feed<Port>(byte);
	}


	void FeedPacket(std::span<const uint8> packet) {
		stack.template FeedPacket<Port>(packet);
	}
};


template<std::size_t Size>
bool BytesAre(const ChainSink& sink, const std::array<uint8, Size>& expected) {
	if (sink.byteCount != Size) {
		return false;
	}

	for (std::size_t index = 0; index < Size; index++) {
		if (sink.bytes[index] != expected[index]) {
			return false;
		}
	}

	return true;
}


template<std::size_t Size>
bool PacketIs(const ChainSink& sink, std::size_t packet, const std::array<uint8, Size>& expected) {
	if (packet >= sink.packetCount || sink.packetLength[packet] != Size) {
		return false;
	}

	for (std::size_t index = 0; index < Size; index++) {
		if (sink.packets[packet][index] != expected[index]) {
			return false;
		}
	}

	return true;
}


void ResetPortChainState() {
	ResetTestState();
	portChainDelivered = 0;
	portChainLastPeer = 255;
	portChainLastPayload = 0;
}


// The two packet lines of a two-port chain.
struct PacketPortLines {
	PacketLine first{VUB::Faults{}};
	PacketLine second{VUB::Faults{}};
};


// One port with the XOR transform over a packet link, one port with no transform. An own packet to a peer with no route goes out on
// both ports: port 0's bytes are the Address-level packet encoded by the XOR transform (its documented wire format), and port 1's bytes
// are the Address-level packet itself. The two ports keep their own chains.
using TransformPortsStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4>>()
		.Port<+[] {
			return VUB::Hop().Transform<XorTransform>().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.MaxPayload(16)
		.OnReceive<&PortChainReceive>()
		.Clock<&TestClock>();
}>;


void TestEachPortEncodesWithItsOwnTransform() {
	ResetPortChainState();
	PacketPortLines lines;
	TransformPortsStack stack(lines.first.a, lines.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 2> payload{0x11, 0x22};
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();

	ChainSink encoded;
	ChainSink plain;
	lines.first.DeliverToB(encoded);
	lines.second.DeliverToB(plain);

	// The Address-level packet is dst 05, src 01, then 11 22. XOR at index i is byte i XOR (A5 XOR i * 25): A0 81 FE E8, then the
	// sum 07 and the XOR 37 of the encrypted bytes.
	const std::array<uint8, 6> encodedPacket{0xA0, 0x81, 0xFE, 0xE8, 0x07, 0x37};
	const std::array<uint8, 4> plainPacket{0x05, 0x01, 0x11, 0x22};
	SIM_EXPECT(PacketIs(encoded, 0, encodedPacket));
	SIM_EXPECT(encoded.packetCount == 1);
	SIM_EXPECT(PacketIs(plain, 0, plainPacket));
	SIM_EXPECT(plain.packetCount == 1);
	SIM_EXPECT(portChainDelivered == 0);
}


// A packet that arrives on the transformed port is de-framed by nothing, decoded by the port's transform and then read by the address
// block: the handler sees the sender's peer and the original payload. A packet whose check bytes are wrong is dropped as a transform
// error and reaches no handler.
void TestReceiveDecodesThePortTransform() {
	ResetPortChainState();
	PacketPortLines lines;
	TransformPortsStack stack(lines.first.a, lines.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());

	// The peer sends dst 01, src 05, payload 33, encoded: A4 85 DC, sum 05, XOR FD.
	const std::array<uint8, 5> encodedPacket{0xA4, 0x85, 0xDC, 0x05, 0xFD};
	SIM_EXPECT(lines.first.b.Send(encodedPacket) == ResultStatus::ok);
	StackFeed<TransformPortsStack, 0> feed{stack};
	lines.first.DeliverToA(feed);
	stack.Process();
	SIM_EXPECT(portChainDelivered == 1);
	SIM_EXPECT(portChainLastPeer == 0);
	SIM_EXPECT(portChainLastPayload == 0x33);
	SIM_EXPECT(stack.Drops().transformError == 0);

	// One encrypted byte changed: the sum no longer matches, so the decode fails and the packet is counted.
	std::array<uint8, 5> broken = encodedPacket;
	broken[2] = static_cast<uint8>(broken[2] ^ 0x01);
	SIM_EXPECT(lines.first.b.Send(broken) == ResultStatus::ok);
	lines.first.DeliverToA(feed);
	stack.Process();
	SIM_EXPECT(portChainDelivered == 1);
	SIM_EXPECT(stack.Drops().transformError == 1);
}


// One port with flag framing over a stream link, one port with no framing over a packet link. An own packet goes out on both: the
// stream port's line carries the framed Address-level packet, and the packet port carries it whole. A frame that arrives on the stream
// port is de-framed and delivered; a frame whose checks fail is counted as a framing error.
using FramedPortStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4>>()
		.Port<+[] {
			return VUB::Hop().Framing<FlagFraming>().Link<StreamEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.MaxPayload(16)
		.OnReceive<&PortChainReceive>()
		.Clock<&TestClock>();
}>;


void TestStreamPortFramesAndDeframes() {
	ResetPortChainState();
	StreamLine stream(VUB::Faults{});
	PacketLine packet(VUB::Faults{});
	FramedPortStack stack(stream.a, packet.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 2> payload{0x11, 0x22};
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();

	ChainSink framed;
	ChainSink plain;
	stream.DeliverToB(framed);
	packet.DeliverToB(plain);

	// The frame of dst 05, src 01, payload 11 22: flag, the four bytes, their sum 39 and XOR 37, then the closing flag.
	const std::array<uint8, 8> frame{0x7E, 0x05, 0x01, 0x11, 0x22, 0x39, 0x37, 0x7E};
	const std::array<uint8, 4> plainPacket{0x05, 0x01, 0x11, 0x22};
	SIM_EXPECT(BytesAre(framed, frame));
	SIM_EXPECT(PacketIs(plain, 0, plainPacket));

	// The peer sends dst 01, src 05, payload 44 as a frame: sum 4A, XOR 40. The port de-frames it and the address block delivers it.
	const std::array<uint8, 7> incoming{0x7E, 0x01, 0x05, 0x44, 0x4A, 0x40, 0x7E};
	StackFeed<FramedPortStack, 0> feed{stack};
	for (uint8 byte : incoming) {
		stream.toA.Push(std::span<const uint8>(&byte, 1));
	}

	stream.DeliverToA(feed);
	stack.Process();
	SIM_EXPECT(portChainDelivered == 1);
	SIM_EXPECT(portChainLastPeer == 0);
	SIM_EXPECT(portChainLastPayload == 0x44);
	SIM_EXPECT(stack.Drops().framingError == 0);

	// The same frame with a wrong sum: the framing reports a broken frame, counted, and nothing reaches the handler.
	std::array<uint8, 7> broken = incoming;
	broken[4] = 0x4B;
	for (uint8 byte : broken) {
		stream.toA.Push(std::span<const uint8>(&byte, 1));
	}

	stream.DeliverToA(feed);
	stack.Process();
	SIM_EXPECT(portChainDelivered == 1);
	SIM_EXPECT(stack.Drops().framingError == 1);
}


// A forwarding chain: port 0 is a plain packet link, port 1 is a stream link with the XOR transform and flag framing. A packet for an
// unknown destination arrives on port 0, its count is lowered, and the copy leaves port 1 encoded by that port's transform and framed
// by its framing. Port 0 gets no copy.
using ForwardChainStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Transform<XorTransform>().Framing<FlagFraming>().Link<StreamEnd>();
		}>()
		.MaxPayload(16)
		.OnReceive<&PortChainReceive>()
		.Clock<&TestClock>();
}>;


void TestForwardEncodesAndFramesOnTheOutgoingPort() {
	ResetPortChainState();
	PacketLine arrival(VUB::Faults{});
	StreamLine departure(VUB::Faults{});
	ForwardChainStack stack(arrival.a, departure.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	// Flags 0, count 4, dst 07, src 02, payload C3: a forward, lowered to count 3.
	const std::array<uint8, 5> forwardPacket{0x00, 0x04, 0x07, 0x02, 0xC3};
	SIM_EXPECT(arrival.b.Send(forwardPacket) == ResultStatus::ok);
	StackFeed<ForwardChainStack, 0> feed{stack};
	arrival.DeliverToA(feed);
	stack.Process();

	ChainSink atArrival;
	ChainSink atDeparture;
	arrival.DeliverToB(atArrival);
	departure.DeliverToB(atDeparture);
	SIM_EXPECT(atArrival.packetCount == 0);

	// The forwarded packet is 00 03 07 02 C3. XOR gives A5 83 E8 C8 F2 with the checks CA F4, so the encoded packet is
	// A5 83 E8 C8 F2 CA F4. The frame's checks over those seven bytes are sum 88 and XOR CA.
	const std::array<uint8, 11> frame{0x7E, 0xA5, 0x83, 0xE8, 0xC8, 0xF2, 0xCA, 0xF4, 0x88, 0xCA, 0x7E};
	SIM_EXPECT(BytesAre(atDeparture, frame));
	SIM_EXPECT(portChainDelivered == 0);
	SIM_EXPECT(stack.Drops().transformError == 0);
	SIM_EXPECT(stack.Drops().forward.forwardEncodeError == 0);
}


// A transform that refuses every encode, for the forwarding failure counter.
struct RefusingTransform {
	static constexpr std::size_t growth = 0;
	static constexpr uint32 fingerprint = 0x52454631;


	Result<std::size_t> Encode(const VUB::Meta&, std::span<const uint8>, std::span<uint8>) {
		return ResultStatus::invalidParameter;
	}


	Result<std::size_t> Decode(const VUB::Meta&, std::span<uint8> packet) {
		return packet.size();
	}
};


using RefusingPortStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Transform<RefusingTransform>().Link<PacketEnd>();
		}>()
		.MaxPayload(16)
		.OnReceive<&PortChainReceive>()
		.Clock<&TestClock>();
}>;


// A forward whose target port refuses the encode is counted as a forward encode error, and nothing is queued on that port.
void TestForwardEncodeErrorIsCounted() {
	ResetPortChainState();
	PacketPortLines lines;
	RefusingPortStack stack(lines.first.a, lines.second.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	const std::array<uint8, 5> forwardPacket{0x00, 0x04, 0x07, 0x02, 0xC3};
	SIM_EXPECT(lines.first.b.Send(forwardPacket) == ResultStatus::ok);
	StackFeed<RefusingPortStack, 0> feed{stack};
	lines.first.DeliverToA(feed);
	stack.Process();

	ChainSink atSecond;
	lines.second.DeliverToB(atSecond);
	SIM_EXPECT(atSecond.packetCount == 0);
	SIM_EXPECT(stack.Drops().forward.forwardEncodeError == 1);
	SIM_EXPECT(stack.Drops().forward.forwardTooLong == 0);
	SIM_EXPECT(stack.Drops().forward.forwardLinkDown == 0);
	SIM_EXPECT(stack.Drops().forward.forwardQueueFull == 0);
}


// A port whose link takes 128 bytes and one whose link takes 64. The chain's own packet bound is 21 bytes, so the builder accepts both
// ports. A packet of 100 bytes arrives on the wide port: the narrow port cannot take the copy, so it is counted as too long and is not
// queued (design 4.3 step 3, 4.6).
using WideArrivalStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Port<+[] {
			return VUB::Hop().Link<VUB::PacketEnd<128, 512>>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<VUB::PacketEnd<64, 512>>();
		}>()
		.MaxPayload(16)
		.OnReceive<&PortChainReceive>()
		.Clock<&TestClock>();
}>;


void TestForwardTooLongIsCounted() {
	ResetPortChainState();
	VUB::PacketLine<128, 512> arrival(VUB::Faults{});
	VUB::PacketLine<64, 512> departure(VUB::Faults{});
	WideArrivalStack stack(arrival.a, departure.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);

	std::array<uint8, 100> forwardPacket{};
	forwardPacket[0] = 0x00;
	forwardPacket[1] = 0x04;
	forwardPacket[2] = 0x07;
	forwardPacket[3] = 0x02;
	for (std::size_t index = 4; index < forwardPacket.size(); index++) {
		forwardPacket[index] = static_cast<uint8>(index);
	}

	SIM_EXPECT(arrival.b.Send(forwardPacket) == ResultStatus::ok);
	StackFeed<WideArrivalStack, 0> feed{stack};
	arrival.DeliverToA(feed);
	stack.Process();

	ChainSink atSecond;
	departure.DeliverToB(atSecond);
	SIM_EXPECT(atSecond.packetCount == 0);
	SIM_EXPECT(stack.Drops().forward.forwardTooLong == 1);
	SIM_EXPECT(stack.Drops().forward.forwardEncodeError == 0);
	SIM_EXPECT(stack.Drops().forward.forwardLinkDown == 0);
	SIM_EXPECT(stack.Drops().forward.forwardQueueFull == 0);
}


// A forwarding chain whose outgoing port is a stream link with a framing and no send queue.
using PendingFramedPortStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4, true, true, true, true, 4>>()
		.Port<+[] {
			return VUB::Hop().Link<PacketEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Framing<FlagFraming>().Link<StreamEnd>();
		}>()
		.MaxPayload(16)
		.OnReceive<&PortChainReceive>()
		.Clock<&TestClock>();
}>;


// A port without a send queue takes one packet at a time: while its frame is still being written, a forwarded copy is counted as a full
// queue and an own send is refused as busy before any port takes a copy (design 4.5, 4.6).
void TestANoQueuePortRefusesWhileItsFrameIsPending() {
	ResetPortChainState();
	PacketLine arrival(VUB::Faults{});
	StreamLine departure(VUB::Faults{});
	PendingFramedPortStack stack(arrival.a, departure.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());
	StackFeed<PendingFramedPortStack, 0> feed{stack};

	// The stream end takes no bytes, so the frame of the first forwarded copy stays in the hop.
	departure.a.StartRound(0);
	const std::array<uint8, 5> forwardPacket{0x00, 0x04, 0x07, 0x02, 0xC3};
	SIM_EXPECT(arrival.b.Send(forwardPacket) == ResultStatus::ok);
	arrival.DeliverToA(feed);
	stack.Process();
	ChainSink pending;
	departure.DeliverToB(pending);
	SIM_EXPECT(pending.byteCount == 0);
	SIM_EXPECT(stack.Drops().forward.forwardQueueFull == 0);

	// A second forwarded copy finds the outgoing hop busy: counted and dropped.
	const std::array<uint8, 5> second{0x00, 0x04, 0x07, 0x03, 0xD4};
	SIM_EXPECT(arrival.b.Send(second) == ResultStatus::ok);
	arrival.DeliverToA(feed);
	stack.Process();
	SIM_EXPECT(stack.Drops().forward.forwardQueueFull == 1);
	SIM_EXPECT(stack.Drops().forward.forwardLinkDown == 0);

	// An own send with no route would take both ports. The busy stream port refuses the whole send before port 0 takes a copy.
	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0xE5};
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::busy);
	stack.Process();
	ChainSink atArrival;
	arrival.DeliverToB(atArrival);
	SIM_EXPECT(atArrival.packetCount == 0);

	// The link takes bytes again, and the first frame completes: flag, the five bytes, their sum CF and XOR C5, flag.
	departure.a.StartRound(100);
	stack.Process();
	ChainSink firstFrame;
	departure.DeliverToB(firstFrame);
	const std::array<uint8, 9> frame{0x7E, 0x00, 0x03, 0x07, 0x02, 0xC3, 0xCF, 0xC5, 0x7E};
	SIM_EXPECT(BytesAre(firstFrame, frame));
}


// Two reporting ports, one a stream link with a framing and no send queue, the other a packet link. With every port down under Wait, an
// application packet has nowhere to wait on the stream port, so the send is refused as busy and the caller keeps it; when the ports
// come back, the same send goes out on both.
using WaitingFramedPortStack = VUB::Stack<+[] {
	return VUB::Builder()
		.CountDrops()
		.Address<VUB::Address<1, 4>>()
		.Port<+[] {
			return VUB::Hop().Framing<FlagFraming>().Link<ReportingStreamEnd>();
		}>()
		.Port<+[] {
			return VUB::Hop().Link<ReportingPacketEnd>();
		}>()
		.MaxPayload(16)
		.OnReceive<&PortChainReceive>()
		.Clock<&TestClock>();
}>;


void TestAStreamPortWithNoQueueRefusesWhileEveryPortIsDown() {
	ResetPortChainState();
	ReportingStreamLine stream(VUB::Faults{});
	ReportingPacketLine packet(VUB::Faults{});
	WaitingFramedPortStack stack(stream.a, packet.a);
	SIM_EXPECT(stack.SetAddress(VUB::Node<1>{{0x01}}) == ResultStatus::ok);
	SIM_EXPECT(stack.Peers().Add(VUB::Node<1>{{0x05}}).IsOk());
	stack.Process();

	stream.SetLinkUp(false);
	packet.SetLinkUp(false);
	testNowUs = 100;
	stack.Process();

	VUB::AddressMeta meta;
	meta.peer = 0;
	const std::array<uint8, 1> payload{0xE5};
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::busy);
	stack.Process();

	ChainSink whileDown;
	stream.DeliverToB(whileDown);
	SIM_EXPECT(whileDown.byteCount == 0);

	stream.SetLinkUp(true);
	packet.SetLinkUp(true);
	testNowUs = 200;
	stack.Process();
	SIM_EXPECT(stack.Send(payload, meta) == ResultStatus::ok);
	stack.Process();

	ChainSink framed;
	ChainSink plain;
	stream.DeliverToB(framed);
	packet.DeliverToB(plain);
	SIM_EXPECT(framed.byteCount > 0);
	SIM_EXPECT(plain.packetCount == 1);
}


int main() {
	TestEachPortEncodesWithItsOwnTransform();
	TestReceiveDecodesThePortTransform();
	TestStreamPortFramesAndDeframes();
	TestForwardEncodesAndFramesOnTheOutgoingPort();
	TestForwardEncodeErrorIsCounted();
	TestForwardTooLongIsCounted();
	TestANoQueuePortRefusesWhileItsFrameIsPending();
	TestAStreamPortWithNoQueueRefusesWhileEveryPortIsDown();
	return SimFinish("TestVubPortChain");
}
