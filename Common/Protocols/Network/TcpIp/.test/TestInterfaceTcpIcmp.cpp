#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>


// The ICMP errors that quote a TCP segment (RFC 792, RFC 5927 section 4.1, RFC 1191 section 4). Codes 0, 1 and 5 are soft errors, codes 2 and 3
// fail a connection that is opening, codes 2 and 3 are soft errors otherwise, and code 4 lowers the segment size to the next-hop MTU less the 40
// bytes of the two headers, never below 536 bytes. A quoted sequence number that is not in flight, a quote of another connection, and every
// other code are counted in icmpIgnored.
using namespace InterfaceTest;


inline constexpr std::array<uint8, 4> icmpTestData = { 'a', 'b', 'c', 'd' };


// Opens a connection by hand: the connect, the ARP reply of B (unused when B is known already), and the SYN that the host sends. The SYN is found
// in the sent log after the connect, so a connection opened after another one is found too.
static void OpenByHand(TcpInterfaceStatistics& host, SimulatedLink& link, const TcpIp::TcpSocketSettings& settings, TcpIp::TcpSocket& socket, uint16& localPort, uint32& localSequence) {
	std::size_t before = link.SentCount();
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(opened.IsOk());
	socket = opened.Value();
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	std::size_t syn = before;
	while (syn < link.SentCount() && !(SentIsTcp(link, syn) && SentFlags(link, syn) == tcpSyn)) {
		syn++;
	}

	VHAL_CHECK(syn < link.SentCount());
	localPort = SentSourcePort(link, syn);
	localSequence = SentSequence(link, syn);
}


// The SYN,ACK that establishes the connection, with a window of 4096 and an MSS of 1000.
static void Establish(TcpInterfaceStatistics& host, SimulatedLink& link, uint16 localPort, uint32 localSequence) {
	TcpIp::TcpSegment synAck = MakeSegment(peerPort, localPort, 20480U, localSequence + 1U, static_cast<uint8>(tcpSyn | tcpAck), 4096U);
	synAck.maximumSegmentSize = 1000U;
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, synAck, 0x0800U)));
	host.Poll();
}


// The error that quotes the SYN of a connection that is opening (code 1 is a soft error): the connection keeps going, and at its connect
// timeout it fails with the soft error, not with connectionTimedOut (RFC 1122 section 4.2.3.9).
static void SoftErrorIsReportedAtTheTimeout() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings settings;
	settings.connectTimeoutMs = 3000U;
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, settings, socket, localPort, localSequence);

	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 1U, 0U, addressA, addressB, localPort, peerPort, localSequence)));
	host.Poll();
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::ok);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 0U);

	simulatedNowMs = 4000U;
	host.Poll();
	status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::networkIsUnreachable);
}


// Code 3 quotes a SYN: the connection that is opening fails at once with connectionRefused (RFC 9293 section 3.10.7.3, the port is closed).
// Once it is established, the same code is a soft error only: the connection keeps its state and its error stays ok.
static void PortUnreachableRefusesOnlyTheOpening() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket opening;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, opening, localPort, localSequence);
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, addressA, addressB, localPort, peerPort, localSequence)));
	host.Poll();
	Result<TcpIp::TcpStatus> refused = host.StatusOf(opening);
	VHAL_CHECK(refused.IsOk());
	VHAL_CHECK(refused.Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK_EQ(refused.Value().error, ResultStatus::connectionRefused);
	VHAL_CHECK_EQ(host.CloseTcp(opening), ResultStatus::ok);

	TcpIp::TcpSocket open;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, open, localPort, localSequence);
	Establish(host, link, localPort, localSequence);
	Result<uint32> queued = host.SendTcp(open, std::span<const uint8>(icmpTestData.data(), icmpTestData.size()));
	VHAL_CHECK(queued.IsOk());
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, addressA, addressB, localPort, peerPort, localSequence + 1U)));
	host.Poll();
	Result<TcpIp::TcpStatus> established = host.StatusOf(open);
	VHAL_CHECK(established.IsOk());
	VHAL_CHECK(established.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK_EQ(established.Value().error, ResultStatus::ok);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 0U);
}


// Code 4 with a next-hop MTU of 576 lowers the segment size to 536 (RFC 1191 section 6.4): the data that goes out after it has segments of at
// most 536 bytes, where the peer's MSS of 1000 would have made 1000. A next-hop MTU of 0 is ignored and counted (RFC 1191 section 5), and so is
// a code that the module does not use.
static void FragmentationNeededLowersTheSegmentSize() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, socket, localPort, localSequence);
	Establish(host, link, localPort, localSequence);

	Result<uint32> queued = host.SendTcp(socket, std::span<const uint8>(icmpTestData.data(), icmpTestData.size()));
	VHAL_CHECK(queued.IsOk());
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 4U, 576U, addressA, addressB, localPort, peerPort, localSequence + 1U)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 0U);

	std::size_t before = link.SentCount();
	std::array<uint8, 1400> bulk{};
	queued = host.SendTcp(socket, bulk);
	VHAL_CHECK(queued.IsOk());
	VHAL_CHECK(link.SentCount() > before);
	for (std::size_t index = before; index < link.SentCount(); index++) {
		VHAL_CHECK(static_cast<std::size_t>(ReadBe16(link.SentFrame(index), 16U)) <= 20U + 20U + 536U);
	}

	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 4U, 0U, addressA, addressB, localPort, peerPort, localSequence + 1U)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);

	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 6U, 0U, addressA, addressB, localPort, peerPort, localSequence + 1U)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 2U);
}


// A quoted sequence number that is not in flight, a quote of another remote end, and a quote that is not TCP are all ignored and counted. The
// connection is unchanged by each of them, even for a code that would otherwise fail it.
static void QuotesThatAreNotOursAreIgnored() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, socket, localPort, localSequence);

	// The SYN is in flight: its sequence number is the initial one. The number after it is not yet sent.
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, addressA, addressB, localPort, peerPort, localSequence + 1U)));
	host.Poll();
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);

	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, addressA, Ipv4Address(192, 168, 1, 99), localPort, peerPort, localSequence)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 2U);

	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, addressA, addressB, static_cast<uint16>(localPort + 1U), peerPort, localSequence)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 3U);

	status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::ok);
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
}


int main() {
	SoftErrorIsReportedAtTheTimeout();
	PortUnreachableRefusesOnlyTheOpening();
	FragmentationNeededLowersTheSegmentSize();
	QuotesThatAreNotOursAreIgnored();
	return VhalCheck::Finish("TestInterfaceTcpIcmp");
}
