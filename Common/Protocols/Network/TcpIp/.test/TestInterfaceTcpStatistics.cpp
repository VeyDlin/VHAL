#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>


// The counters of the TCP segments of the interface. segmentsSent counts each TCP segment that the module gives to IPv4 and that IPv4 takes,
// the resets included: the answer to a segment with no connection, the RST of AbortTcp() and the RST of a connection's output. resetsSent
// counts those of them that are resets. A segment that waits for an ARP reply counts as sent. Where no segment waits and the link takes every
// one, segmentsSent equals the TCP frames on the wire.
using namespace InterfaceTest;


// A segment of the peer to our connection, with its text. The text is kept by the caller until the frame is delivered.
static TestFrame PeerData(uint16 destinationPort, uint32 sequence, uint32 acknowledgment, uint8 flags, uint16 window, std::span<const uint8> data) {
	TcpIp::TcpSegment segment = MakeSegment(peerPort, destinationPort, sequence, acknowledgment, flags, window);
	segment.data = data;
	return PeerSegment(macB, macA, addressB, addressA, segment, 0x0500U);
}


// The answer to a segment for no connection is a reset, and the link takes it as a TCP frame. It is counted in resetsSent and in segmentsSent.
static void ResetAnswerIsCountedAsSegment() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSegment segment = MakeSegment(80U, 9999U, 5000U, 0U, tcpSyn, 1024U);
	TestFrame frame = PeerSegment(macB, macA, addressB, addressA, segment, 7U);
	VHAL_CHECK(Deliver(link, frame));
	host.Poll();
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.resetsSent, 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, static_cast<uint32>(CountSentTcp(link)));
}


// The RST of AbortTcp() is a segment that the module gave to IPv4: segmentsSent counts it with resetsSent.
static void AbortResetIsCountedAsSegment() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	TcpIp::TcpStatistics before = host.GetTcpStatistics();
	VHAL_CHECK_EQ(host.AbortTcp(socket), ResultStatus::ok);
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.resetsSent, before.resetsSent + 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, before.segmentsSent + 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, static_cast<uint32>(CountSentTcp(link)));
}


// The RST that CloseTcp() leaves for unread bytes goes out in the output of the connection: it is counted in both counters as well.
static void OutputResetIsCountedAsSegment() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	std::array<uint8, 5> five{ 'h', 'e', 'l', 'l', 'o' };
	VHAL_CHECK(Deliver(link, PeerData(localPort, 20481U, localSequence, tcpAck, 65535U, five)));
	host.Poll();
	TcpIp::TcpStatistics before = host.GetTcpStatistics();
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.resetsSent, before.resetsSent + 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, before.segmentsSent + 1U);
	VHAL_CHECK_EQ(statistics.segmentsSent, static_cast<uint32>(CountSentTcp(link)));
}


// A SYN to a host whose MAC is not known waits for the ARP reply: the link has seen only the ARP request, and no TCP frame. The SYN counts as
// sent, since the module gave it to IPv4 and IPv4 took it into the pending table.
static void SegmentWaitingForArpCountsAsSent() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpSocket> handle = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(handle.IsOk());
	TcpIp::TcpStatistics statistics = host.GetTcpStatistics();
	VHAL_CHECK_EQ(statistics.segmentsSent, 1U);
	VHAL_CHECK_EQ(statistics.resetsSent, 0U);
	VHAL_CHECK_EQ(CountSentTcp(link), 0U);
}


int main() {
	ResetAnswerIsCountedAsSegment();
	AbortResetIsCountedAsSegment();
	OutputResetIsCountedAsSegment();
	SegmentWaitingForArpCountsAsSent();
	return VhalCheck::Finish("TestInterfaceTcpStatistics");
}
