#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>


// The ICMP errors that quote a TCP segment (RFC 792 section "Destination Unreachable Message", RFC 9293 section 3.9.2.2, RFC 1122 section 4.2.3.9,
// RFC 5927 section 4.1, RFC 1191 section 4). Codes 0, 1 and 5 are soft errors. Codes 2 and 3 refuse an opening connection and are soft errors
// otherwise. Code 4 lowers the segment size to the next-hop MTU less the 40 bytes of the two headers, with the MTU read as at least 576 bytes, and
// a next-hop MTU of 0 or below 68 is ignored. A quoted sequence number that is not in flight, a quote of another connection, a quote that is not
// TCP or that is cut short, and every other code are counted in icmpIgnored. A test without Tcp() counts the error in icmpIgnored too.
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


// The error that quotes the SYN of a connection that is opening, with code 0, 1 or 5: a soft error. The connection keeps going, and at its
// connect timeout it fails with networkIsUnreachable, not with connectionTimedOut (RFC 9293 section 3.9.2.2: the soft errors are reported to the
// application, and TCP does not abort).
static void SoftErrorIsReportedAtTheTimeout(uint8 code) {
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

	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, code, 0U, addressA, addressB, localPort, peerPort, localSequence)));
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


// Code 2 (protocol unreachable) and code 3 (port unreachable) quote the SYN of a connection that is opening: it fails at once with
// connectionRefused. RFC 9293 section 3.9.2.2 calls codes 2 to 4 hard errors. The connection that is opening takes that rule, and the
// established one does not (see SoftErrorOfEstablishedConnection). The connection is closed, and CloseTcp releases its slot.
static void RefusesTheOpening(uint8 code) {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket opening;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, opening, localPort, localSequence);
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, code, 0U, addressA, addressB, localPort, peerPort, localSequence)));
	host.Poll();
	Result<TcpIp::TcpStatus> refused = host.StatusOf(opening);
	VHAL_CHECK(refused.IsOk());
	VHAL_CHECK(refused.Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK_EQ(refused.Value().error, ResultStatus::connectionRefused);
	VHAL_CHECK_EQ(host.CloseTcp(opening), ResultStatus::ok);
}


// Each code of a soft error, and codes 2 and 3 once the connection is established, leaves the connection established with its error ok: the
// error is only stored (RFC 9293 section 3.9.2.2, MUST-56), and nothing is counted as ignored. The SYN is acknowledged and 4 bytes are in flight.
static void SoftErrorOfEstablishedConnection(uint8 code) {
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
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, code, 0U, addressA, addressB, localPort, peerPort, localSequence + 1U)));
	host.Poll();
	Result<TcpIp::TcpStatus> established = host.StatusOf(socket);
	VHAL_CHECK(established.IsOk());
	VHAL_CHECK(established.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK_EQ(established.Value().error, ResultStatus::ok);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 0U);
}


// The next-hop MTU of code 4 (RFC 1191 section 4) sets the segment size of the data that follows, and the peer's MSS of 1000 is the size before it.
// Four bytes are in flight first, so the quoted sequence number is in flight. A value of 0 (a router of the old style, which sends no MTU, RFC
// 1191 section 5) and a value below 68 (every router must forward a datagram of 68 octets, RFC 1191 section 4) are ignored and counted. A value
// of 68, 575 or 576 is read as 576, so the segments are 536 bytes (RFC 1191 section 6.4). A value of 1400 or 9000 is above the segment size, so
// it never raises it, and the segments stay 1000 bytes. Each case has a new connection, so the segment size of one case does not reach the next.
static void NextHopMtuSetsTheSegmentSize(uint16 nextHopMtu, std::size_t expectedSegmentBytes, uint32 expectedIgnored) {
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
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 4U, nextHopMtu, addressA, addressB, localPort, peerPort, localSequence + 1U)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, expectedIgnored);

	std::size_t before = link.SentCount();
	std::array<uint8, 1400> bulk{};
	queued = host.SendTcp(socket, bulk);
	VHAL_CHECK(queued.IsOk());
	std::size_t dataFrames = 0U;
	for (std::size_t index = before; index < link.SentCount(); index++) {
		if (!SentIsTcp(link, index)) {
			continue;
		}

		std::size_t payload = static_cast<std::size_t>(ReadBe16(link.SentFrame(index), 16U)) - 40U;
		if (payload == 0U) {
			continue;
		}

		if (dataFrames == 0U) {
			VHAL_CHECK_EQ(payload, expectedSegmentBytes);
		}

		VHAL_CHECK(payload <= expectedSegmentBytes);
		dataFrames++;
	}

	VHAL_CHECK(dataFrames > 0U);
}


// RFC 1191 section 6.4 with the rule of LowerSegmentSize: before the connection is established the send segment size is the peer's MSS option, so a
// next-hop MTU that comes in SYN-SENT changes nothing. The MTU of 576 would lower the default segment of 1024 bytes, so the first data segment after
// the handshake must still carry the 1000 bytes of the peer's MSS option, and its sequence number must be the one after our SYN.
static void PathMtuBeforeTheHandshakeChangesNothing() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, socket, localPort, localSequence);
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 4U, 576U, addressA, addressB, localPort, peerPort, localSequence)));
	host.Poll();
	Establish(host, link, localPort, localSequence);

	std::size_t before = link.SentCount();
	std::array<uint8, 1400> bulk{};
	VHAL_CHECK(host.SendTcp(socket, bulk).IsOk());
	host.Poll();
	bool found = false;
	for (std::size_t index = before; index < link.SentCount() && !found; index++) {
		if (!SentIsTcp(link, index) || ReadBe16(link.SentFrame(index), 16U) == 40U) {
			continue;
		}

		VHAL_CHECK_EQ(ReadBe16(link.SentFrame(index), 16U) - 40U, 1000U);
		VHAL_CHECK_EQ(SentSequence(link, index), localSequence + 1U);
		found = true;
	}

	VHAL_CHECK(found);
}


// A quoted sequence number that is not in flight, a quote of another remote end, of another remote port, of another local port, or of a source
// that is not ours, is ignored and counted. The connection is unchanged by each of them, even for a code that would otherwise fail it.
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

	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, addressA, addressB, localPort, static_cast<uint16>(peerPort + 1U), localSequence)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 4U);

	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, Ipv4Address(192, 168, 1, 99), addressB, localPort, peerPort, localSequence)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 5U);

	status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::ok);
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
}


// RFC 5927 section 4.1 checks SND.UNA =< SEG.SEQ < SND.NXT. The implementation checks the number below sendMaximum, the highest number sent, which
// is SND.NXT while nothing is resent (a time-out moves SND.NXT back, and the two differ then; see the report). This test is the case where both
// agree. With 4 bytes in flight, the numbers below SND.UNA and from sendMaximum on are ignored, and those in flight are accepted.
static void SequenceOutsideTheWindowIsIgnored() {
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

	// SND.UNA is the initial number plus one, the byte after the SYN; sendMaximum is that plus the 4 bytes.
	std::array<uint32, 4> outside = {
		localSequence,
		static_cast<uint32>(localSequence - 1000U),
		static_cast<uint32>(localSequence + 5U),
		static_cast<uint32>(localSequence + 1000U)
	};
	uint32 ignored = 0U;
	for (uint32 sequence : outside) {
		VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 0U, 0U, addressA, addressB, localPort, peerPort, sequence)));
		host.Poll();
		ignored++;
		VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, ignored);
	}

	std::array<uint32, 2> inFlight = { static_cast<uint32>(localSequence + 1U), static_cast<uint32>(localSequence + 4U) };
	for (uint32 sequence : inFlight) {
		VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 0U, 0U, addressA, addressB, localPort, peerPort, sequence)));
		host.Poll();
		VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, ignored);
	}

	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::ok);
}


// A quote of UDP is not a quote of TCP: with the same ports and the number in flight, code 3 is ignored and counted, and the connection that is
// opening stays opening. The same quote with protocol 6 refuses it (RFC 792: the quote is the datagram that failed, its IP header first).
static void QuoteOfUdpIsIgnored() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, socket, localPort, localSequence);

	std::array<uint8, 28U> udpQuote = IcmpQuote(addressA, addressB, localPort, peerPort, localSequence, TcpIp::Ipv4Packet::protocolUdp);
	VHAL_CHECK(Deliver(link, IcmpMessage(addressB, macB, macA, addressA, 3U, 0U, udpQuote)));
	host.Poll();
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::ok);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);

	std::array<uint8, 28U> tcpQuote = IcmpQuote(addressA, addressB, localPort, peerPort, localSequence, TcpIp::Ipv4Packet::protocolTcp);
	VHAL_CHECK(Deliver(link, IcmpMessage(addressB, macB, macA, addressA, 3U, 0U, tcpQuote)));
	host.Poll();
	status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::connectionRefused);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);
}


// The quoted datagram cut short at every length from 0 to 27 bytes: the IP header needs 20 bytes and the ports and the sequence number need 8
// more, so every cut quote is ignored and counted, and the connection that is opening is unchanged. The whole 28-byte quote then refuses it.
static void QuoteCutShortIsIgnoredAtEveryLength() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, socket, localPort, localSequence);

	std::array<uint8, 28U> quote = IcmpQuote(addressA, addressB, localPort, peerPort, localSequence, TcpIp::Ipv4Packet::protocolTcp);
	for (std::size_t length = 0U; length < quote.size(); length++) {
		VHAL_CHECK(Deliver(link, IcmpMessage(addressB, macB, macA, addressA, 3U, 0U, std::span<const uint8>(quote.data(), length))));
		host.Poll();
		VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, static_cast<uint32>(length + 1U));
	}

	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::ok);

	VHAL_CHECK(Deliver(link, IcmpMessage(addressB, macB, macA, addressA, 3U, 0U, quote)));
	host.Poll();
	status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::connectionRefused);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, static_cast<uint32>(quote.size()));
}


// Without Tcp() a Destination Unreachable that quotes TCP is not acted on: it is counted in icmpIgnored, as every ICMP message the module does not
// use is (the interface's ICMP path is the same as before the TCP support).
static void WithoutTcpAQuoteIsCountedAsIgnored() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	NoTcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(Deliver(link, IcmpUnreachable(addressB, macB, macA, addressA, 3U, 0U, addressA, addressB, 49152U, peerPort, 1000U)));
	host.Poll();
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);
}


// A connection opened to a given remote port, with the handshake of OpenByHand. The SYN is found in the sent log.
static void OpenByHandTo(TcpInterfaceStatistics& host, SimulatedLink& link, Endpoint remote, const TcpIp::TcpSocketSettings& settings, TcpIp::TcpSocket& socket, uint16& localPort, uint32& localSequence) {
	std::size_t before = link.SentCount();
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(remote, settings);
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


// A quote whose header has 4 words is not a header of ours: the datagram's header is at least 5 words (RFC 791 section 3.1). Its bytes 16 to 19
// are the address 192.168.1.1, which read as the ports of the connection would be the local port 49320 and the remote port 257, and the connection
// below has exactly those ports and the sequence number of its SYN at bytes 20 to 23. The quote is ignored and counted.
static void QuoteWithAHeaderBelowFiveWordsIsIgnored() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings settings;
	settings.localPort = 49320U;
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHandTo(host, link, Endpoint{ addressB, 257U }, settings, socket, localPort, localSequence);
	VHAL_CHECK_EQ(localPort, 49320U);

	std::array<uint8, 28U> quote = IcmpQuote(addressA, addressB, localPort, 257U, localSequence, TcpIp::Ipv4Packet::protocolTcp);
	quote[0] = 0x44U;
	for (std::size_t index = 0U; index < 4U; index++) {
		quote[20U + index] = static_cast<uint8>(localSequence >> (24U - 8U * index));
	}

	VHAL_CHECK(Deliver(link, IcmpMessage(addressB, macB, macA, addressA, 3U, 0U, quote)));
	host.Poll();
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::ok);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);
}


// A quote of the 20-byte header and the two ports, with 4 bytes after them, does not carry the sequence number: the datagram ends there. The frame
// has the sequence number after the datagram's end (in its Ethernet trailer), where a reader that goes past the quote would find it. The quote is
// ignored and counted, and the connection is unchanged.
static void QuoteWithFourBytesAfterTheHeaderIsIgnored() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceStatistics host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket socket;
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	OpenByHand(host, link, TcpIp::TcpSocketSettings{}, socket, localPort, localSequence);

	std::array<uint8, 24U> quote{};
	quote[0] = 0x45U;
	quote[3] = 40U;
	quote[8] = 64U;
	quote[9] = TcpIp::Ipv4Packet::protocolTcp;
	for (std::size_t index = 0U; index < 4U; index++) {
		quote[12U + index] = addressA.bytes[index];
		quote[16U + index] = addressB.bytes[index];
	}

	quote[20] = static_cast<uint8>(localPort >> 8U);
	quote[21] = static_cast<uint8>(localPort & 0xFFU);
	quote[22] = static_cast<uint8>(peerPort >> 8U);
	quote[23] = static_cast<uint8>(peerPort & 0xFFU);
	TestFrame frame = IcmpMessage(addressB, macB, macA, addressA, 3U, 0U, quote);
	for (std::size_t index = 0U; index < 4U; index++) {
		frame.bytes[frame.length + index] = static_cast<uint8>(localSequence >> (24U - 8U * index));
	}

	frame.length += 4U;
	VHAL_CHECK(Deliver(link, frame));
	host.Poll();
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::synSent);
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::ok);
	VHAL_CHECK_EQ(host.GetStatistics().icmpIgnored, 1U);
}


int main() {
	QuoteWithAHeaderBelowFiveWordsIsIgnored();
	QuoteWithFourBytesAfterTheHeaderIsIgnored();
	SoftErrorIsReportedAtTheTimeout(0U);
	SoftErrorIsReportedAtTheTimeout(1U);
	SoftErrorIsReportedAtTheTimeout(5U);
	RefusesTheOpening(2U);
	RefusesTheOpening(3U);
	SoftErrorOfEstablishedConnection(0U);
	SoftErrorOfEstablishedConnection(1U);
	SoftErrorOfEstablishedConnection(2U);
	SoftErrorOfEstablishedConnection(3U);
	SoftErrorOfEstablishedConnection(5U);
	NextHopMtuSetsTheSegmentSize(0U, 1000U, 1U);
	NextHopMtuSetsTheSegmentSize(67U, 1000U, 1U);
	NextHopMtuSetsTheSegmentSize(68U, 536U, 0U);
	NextHopMtuSetsTheSegmentSize(575U, 536U, 0U);
	NextHopMtuSetsTheSegmentSize(576U, 536U, 0U);
	NextHopMtuSetsTheSegmentSize(1400U, 1000U, 0U);
	NextHopMtuSetsTheSegmentSize(9000U, 1000U, 0U);
	PathMtuBeforeTheHandshakeChangesNothing();
	QuotesThatAreNotOursAreIgnored();
	SequenceOutsideTheWindowIsIgnored();
	QuoteOfUdpIsIgnored();
	QuoteCutShortIsIgnoredAtEveryLength();
	WithoutTcpAQuoteIsCountedAsIgnored();
	return VhalCheck::Finish("TestInterfaceTcpIcmp");
}
