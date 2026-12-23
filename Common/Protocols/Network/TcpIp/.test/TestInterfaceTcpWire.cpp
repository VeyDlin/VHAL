#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>


// The link refuses a frame in the middle of a burst, the FIN, and the RST. The wire of a connection is a second SimulatedLink: its queue holds
// eight frames, and when it is full the first link's SendFrame returns busy (SimulatedLink::Inject). A refused segment is not sent: the connection
// keeps it, and the next Poll sends it again, so no byte is lost and none is sent twice (the Sent call only after the link took the frame).
using namespace InterfaceTest;


// Fills a wire to its eight frames, so that the next frame is refused.
static void FillWire(SimulatedLink& wire) {
	std::array<uint8, 60> frame{};
	for (std::size_t index = 0U; index < SimulatedLink::queueDepth; index++) {
		VHAL_CHECK(wire.Inject(frame) == ResultStatus::ok);
	}
}


// The bytes of a TCP frame without options, from the offset of its data: 54 bytes of headers.
static std::span<const uint8> DataOf(std::span<const uint8> frame) {
	std::size_t total = static_cast<std::size_t>(ReadBe16(frame, 16U));
	return frame.subspan(54U, total - 40U);
}


// Takes the next frame of a wire and checks its sequence number and its data against the bytes that were expected, then removes it.
static void TakeSegment(SimulatedLink& wire, uint32 expectedSequence, std::span<const uint8> expectedData) {
	std::span<const uint8> frame = wire.PeekFrame();
	VHAL_CHECK(!frame.empty());
	VHAL_CHECK_EQ(ReadBe32(frame, 38U), expectedSequence);
	std::span<const uint8> data = DataOf(frame);
	VHAL_CHECK_EQ(data.size(), expectedData.size());
	VHAL_CHECK(std::equal(data.begin(), data.end(), expectedData.begin()));
	VHAL_CHECK(wire.ReleaseFrame(frame) == ResultStatus::ok);
}


// A burst of 2048 bytes with a window of 4096 and an MSS of 1000: two full segments go out, and the 48 bytes that remain wait for the ACK
// (Nagle, RFC 9293 section 3.7.4). When the wire refuses the first segment, nothing is sent and nothing is lost; the next Poll sends the same
// two segments, and the rest follows the peer's ACK.
static void BurstRefusedByTheLinkIsSentAgain() {
	simulatedNowMs = 1000U;
	SimulatedLink wire(macB);
	SimulatedLink link(macA);
	SimulatedLink::Connect(link, wire);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 4096U, 1000U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(DrainWire(wire), 4U);

	std::array<uint8, 2048> burst{};
	for (std::size_t index = 0U; index < burst.size(); index++) {
		burst[index] = static_cast<uint8>(index * 7U + 3U);
	}

	FillWire(wire);
	Result<uint32> queued = host.SendTcp(socket, burst);
	VHAL_CHECK(queued.IsOk());
	VHAL_CHECK_EQ(queued.Value(), 2048U);
	VHAL_CHECK_EQ(DrainWire(wire), 8U);

	host.Poll();
	std::span<const uint8> first(burst.data(), 1000U);
	std::span<const uint8> second(burst.data() + 1000U, 1000U);
	TakeSegment(wire, localSequence + 1U, first);
	TakeSegment(wire, localSequence + 1U + 1000U, second);
	VHAL_CHECK_EQ(DrainWire(wire), 0U);

	// The peer takes the two segments: the rest goes out alone.
	TcpIp::TcpSegment ackTwo = MakeSegment(peerPort, localPort, 20481U, localSequence + 1U + 2000U, tcpAck, 4096U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, ackTwo, 0x0600U)));
	host.Poll();
	std::span<const uint8> rest(burst.data() + 2000U, 48U);
	TakeSegment(wire, localSequence + 1U + 2000U, rest);
	VHAL_CHECK_EQ(DrainWire(wire), 0U);
}


// The FIN waits for a refused link (RFC 9293 section 3.6.1): CloseTcp returns ok and the handle is released; the FIN goes out with the next Poll,
// with its place after the data, and the slot stays busy until the FIN is acknowledged.
static void FinRefusedByTheLinkIsSentAgain() {
	simulatedNowMs = 1000U;
	SimulatedLink wire(macB);
	SimulatedLink link(macA);
	SimulatedLink::Connect(link, wire);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 4096U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK_EQ(DrainWire(wire), 4U);

	VHAL_CHECK(socket.IsValid());
	FillWire(wire);
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(DrainWire(wire), 8U);
	host.Poll();
	std::span<const uint8> fin = wire.PeekFrame();
	VHAL_CHECK(!fin.empty());
	VHAL_CHECK(fin[47] == static_cast<uint8>(tcpFin | tcpAck));
	VHAL_CHECK_EQ(ReadBe32(fin, 38U), localSequence + 1U);
	VHAL_CHECK(wire.ReleaseFrame(fin) == ResultStatus::ok);
	VHAL_CHECK_EQ(DrainWire(wire), 0U);
}


// A RST that the link refuses is lost, which is what best effort means (RFC 9293 section 3.10.5): the connection with unread bytes closes at
// once, its slot is free, and nothing is sent again afterwards.
static void ResetRefusedByTheLinkIsNotSentAgain() {
	simulatedNowMs = 1000U;
	SimulatedLink wire(macB);
	SimulatedLink link(macA);
	SimulatedLink::Connect(link, wire);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 4096U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK_EQ(DrainWire(wire), 4U);

	const std::array<uint8, 10> late = { 'l', 'a', 't', 'e', 'd', 'a', 't', 'a', 'x', 'y' };
	TcpIp::TcpSegment data = MakeSegment(peerPort, localPort, 20481U, localSequence + 1U, static_cast<uint8>(tcpPsh | tcpAck), 4096U);
	data.data = late;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, data, 0x0700U)));
	host.Poll();
	simulatedNowMs = 1300U;
	host.Poll();
	VHAL_CHECK_EQ(DrainWire(wire), 1U);

	FillWire(wire);
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	Result<TcpIp::TcpStatus> stale = host.StatusOf(socket);
	VHAL_CHECK(stale.IsErr());
	VHAL_CHECK_EQ(DrainWire(wire), 8U);
	host.Poll();
	VHAL_CHECK_EQ(DrainWire(wire), 0U);
	Result<TcpIp::TcpSocket> reopened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(reopened.IsOk());
}


int main() {
	BurstRefusedByTheLinkIsSentAgain();
	FinRefusedByTheLinkIsSentAgain();
	ResetRefusedByTheLinkIsNotSentAgain();
	return VhalCheck::Finish("TestInterfaceTcpWire");
}
