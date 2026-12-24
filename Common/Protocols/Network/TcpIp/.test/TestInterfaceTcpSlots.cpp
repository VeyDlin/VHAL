#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <array>
#include <cstddef>
#include <cstdio>


// The connections of an interface in use: four at once to one remote end, a slot used again with the stale handle refused, a failed
// connection that keeps its error until it is closed, CloseTcp in each state, AbortTcp, the ARP resolution that answers late or never, and an
// address change. The peer's frames are scripted; the frames of the interface are checked by their fields and their order.
using namespace InterfaceTest;


inline constexpr std::array<uint8, 5> slotData = { 'h', 'e', 'l', 'l', 'o' };


// Four connections to one remote end (RFC 6056 section 3.3.3): the local ports are the candidates of the search in order, so the ports are
// consecutive from the first one; the fifth open is refused with busy. Only the first SYN goes out while ARP is unanswered: the others wait for
// the same resolution and do not take its place, so when the reply comes each one's SYN goes out once, in order.
static void FourConnectionsToOneRemoteEnd() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceFour host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	const TcpIp::TcpSocketSettings settings;
	std::array<TcpIp::TcpSocket, 4> handles{};
	for (std::size_t index = 0U; index < 4U; index++) {
		Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
		VHAL_CHECK(opened.IsOk());
		handles[index] = opened.Value();
		VHAL_CHECK_EQ(static_cast<std::size_t>(handles[index].index), index);
	}

	Result<TcpIp::TcpSocket> fifth = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(fifth.IsErr());
	VHAL_CHECK_EQ(fifth.Error(), ResultStatus::busy);
	for (std::size_t index = 0U; index < 4U; index++) {
		Result<TcpIp::TcpStatus> status = host.StatusOf(handles[index]);
		VHAL_CHECK(status.IsOk());
		VHAL_CHECK_EQ(status.Value().localPort, static_cast<uint16>(TcpInterfaceVectors::lifeLocalPort + index));
	}

	VHAL_CHECK_EQ(link.SentCount(), 2U);
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 6U);
	for (std::size_t index = 0U; index < 4U; index++) {
		VHAL_CHECK(SentIsTcp(link, 2U + index));
		VHAL_CHECK_EQ(SentFlags(link, 2U + index), tcpSyn);
		VHAL_CHECK_EQ(SentSourcePort(link, 2U + index), static_cast<uint16>(TcpInterfaceVectors::lifeLocalPort + index));
	}

	// A slot is used again: the connection on slot 1 is closed in SYN-SENT, so the slot is free, and the handle that named it is stale. The next
	// open takes slot 1 with a new generation and the next ephemeral port.
	VHAL_CHECK_EQ(host.CloseTcp(handles[1]), ResultStatus::ok);
	Result<TcpIp::TcpStatus> stale = host.StatusOf(handles[1]);
	VHAL_CHECK(stale.IsErr());
	VHAL_CHECK_EQ(stale.Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.SendTcp(handles[1], slotData).Error(), ResultStatus::notExist);
	Result<TcpIp::TcpSocket> reopened = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(reopened.IsOk());
	VHAL_CHECK_EQ(static_cast<std::size_t>(reopened.Value().index), 1U);
	VHAL_CHECK(reopened.Value().generation != handles[1].generation);
	VHAL_CHECK_EQ(host.StatusOf(reopened.Value()).Value().localPort, static_cast<uint16>(TcpInterfaceVectors::lifeLocalPort + 4U));
	VHAL_CHECK_EQ(host.StatusOf(handles[1]).Error(), ResultStatus::notExist);
}


// A connection whose SYN is never answered fails at its connect timeout (RFC 1122 section 4.2.3.5). It keeps its slot and its error: the handle
// still names it, an open is refused with busy, and a read gives the error, until CloseTcp frees the slot.
static void FailedConnectionKeepsItsErrorUntilClosed() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings settings;
	settings.connectTimeoutMs = 3000U;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(opened.IsOk());
	TcpIp::TcpSocket socket = opened.Value();
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();

	simulatedNowMs = 3999U;
	host.Poll();
	Result<TcpIp::TcpStatus> waiting = host.StatusOf(socket);
	VHAL_CHECK(waiting.IsOk());
	VHAL_CHECK(waiting.Value().state == TcpIp::TcpState::synSent);
	VHAL_CHECK(waiting.Value().error == ResultStatus::ok);

	simulatedNowMs = 4000U;
	host.Poll();
	Result<TcpIp::TcpStatus> failed = host.StatusOf(socket);
	VHAL_CHECK(failed.IsOk());
	VHAL_CHECK(failed.Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK_EQ(failed.Value().error, ResultStatus::connectionTimedOut);

	Result<TcpIp::TcpSocket> refused = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::busy);
	std::array<uint8, 8> buffer{};
	Result<uint32> read = host.ReceiveTcp(socket, buffer);
	VHAL_CHECK(read.IsErr());
	VHAL_CHECK_EQ(read.Error(), ResultStatus::connectionTimedOut);

	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
	Result<TcpIp::TcpSocket> later = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(later.IsOk());
}


// CloseTcp in the states that the connection can be in (RFC 9293 section 3.10.4): before the SYN is answered, where nothing is sent; established,
// where our FIN goes out at once; and close-wait, where the peer's FIN came first, so the close is the last ACK of RFC 9293 figure 5.
static void CloseTcpInEachState() {
	simulatedNowMs = 1000U;
	{
		SimulatedLink link(macA);
		TcpInterfaceOne host(link);
		VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
		VHAL_CHECK(opened.IsOk());
		std::size_t before = link.SentCount();
		VHAL_CHECK_EQ(host.CloseTcp(opened.Value()), ResultStatus::ok);
		VHAL_CHECK_EQ(CountSentTcp(link), 0U);
		VHAL_CHECK_EQ(link.SentCount(), before);
	}

	{
		SimulatedLink link(macA);
		TcpInterfaceOne host(link);
		VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		uint16 localPort = 0U;
		uint32 localSequence = 0U;
		TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 4096U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
		VHAL_CHECK(socket.IsValid());
		VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
		std::size_t last = link.SentCount() - 1U;
		VHAL_CHECK_EQ(SentFlags(link, last), static_cast<uint8>(tcpFin | tcpAck));
		VHAL_CHECK_EQ(SentSequence(link, last), localSequence + 1U);
	}

	{
		SimulatedLink link(macA);
		TcpInterfaceOne host(link);
		VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		uint16 localPort = 0U;
		uint32 localSequence = 0U;
		TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 4096U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
		TcpIp::TcpSegment fin = MakeSegment(peerPort, localPort, 20481U, localSequence + 1U, static_cast<uint8>(tcpFin | tcpAck), 4096U);
		VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, fin, 0x0500U)));
		host.Poll();
		Result<TcpIp::TcpStatus> closeWait = host.StatusOf(socket);
		VHAL_CHECK(closeWait.IsOk());
		VHAL_CHECK(closeWait.Value().state == TcpIp::TcpState::closeWait);
		VHAL_CHECK(closeWait.Value().peerClosed);
		std::size_t before = link.SentCount();
		VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
		VHAL_CHECK_EQ(link.SentCount(), before + 1U);
		VHAL_CHECK_EQ(SentFlags(link, before), static_cast<uint8>(tcpFin | tcpAck));
	}
}


// AbortTcp (RFC 9293 section 3.10.5): an established connection sends one RST and the slot is free at once. In SYN-SENT no reset is sent, since
// the peer has no connection to tear down.
static void AbortSendsOneResetAndFreesTheSlot() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 4096U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	std::size_t before = link.SentCount();
	VHAL_CHECK_EQ(host.AbortTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK(SentFlags(link, before) == tcpRst);
	VHAL_CHECK_EQ(SentSequence(link, before), localSequence + 1U);
	VHAL_CHECK(host.StatusOf(socket).IsErr());
	Result<TcpIp::TcpSocket> reopened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(reopened.IsOk());

	SimulatedLink quietLink(macA);
	TcpInterfaceOne quiet(quietLink);
	VHAL_CHECK_EQ(quiet.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpSocket> syn = quiet.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(syn.IsOk());
	std::size_t quietBefore = quietLink.SentCount();
	VHAL_CHECK_EQ(quiet.AbortTcp(syn.Value()), ResultStatus::ok);
	VHAL_CHECK_EQ(quietLink.SentCount(), quietBefore);
}


// ARP answers late, before the first retransmission time-out (RFC 826, RFC 6298 section 5): the SYN waits for the reply and goes out once. The
// time-out is counted from the first send, so the next SYN is at 2000 ms, not earlier.
static void ArpAnsweringLateSendsTheSynOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(opened.IsOk());
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	simulatedNowMs = 1500U;
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), 0U);

	simulatedNowMs = 1800U;
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), 1U);
	VHAL_CHECK_EQ(SentFlags(link, 2U), tcpSyn);

	simulatedNowMs = 1999U;
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), 1U);
}


// ARP never answers: no SYN is put on the wire, the resolution sends its requests and drops the packet after the third (RFC 826), and the
// connect timeout ends the connection with connectionTimedOut.
static void ArpNeverAnsweringEndsAtTheConnectTimeout() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocketSettings settings;
	settings.connectTimeoutMs = 5000U;
	Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort }, settings);
	VHAL_CHECK(opened.IsOk());
	TcpIp::TcpSocket socket = opened.Value();
	for (uint32 now = 2000U; now <= 4000U; now += 1000U) {
		simulatedNowMs = now;
		host.Poll();
	}

	VHAL_CHECK_EQ(CountSentTcp(link), 0U);

	// The connect timeout counts from the open at 1000 ms, so it ends at 6000 ms.
	simulatedNowMs = 5999U;
	host.Poll();
	Result<TcpIp::TcpStatus> waiting = host.StatusOf(socket);
	VHAL_CHECK(waiting.IsOk());
	VHAL_CHECK(waiting.Value().state == TcpIp::TcpState::synSent);
	VHAL_CHECK_EQ(waiting.Value().error, ResultStatus::ok);

	simulatedNowMs = 6000U;
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), 0U);
	Result<TcpIp::TcpStatus> status = host.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	VHAL_CHECK_EQ(status.Value().error, ResultStatus::connectionTimedOut);
	VHAL_CHECK(status.Value().state == TcpIp::TcpState::closed);
}


// An address change fails every connection with networkDroppedConnection and sends nothing for it. The same address again changes nothing.
static void ChangedAddressFailsEveryConnection() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 4096U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);

	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	Result<TcpIp::TcpStatus> same = host.StatusOf(socket);
	VHAL_CHECK(same.IsOk());
	VHAL_CHECK(same.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK_EQ(same.Value().error, ResultStatus::ok);

	std::size_t tcpBefore = CountSentTcp(link);
	VHAL_CHECK_EQ(host.SetAddress(addressX, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(CountSentTcp(link), tcpBefore);
	Result<TcpIp::TcpStatus> changed = host.StatusOf(socket);
	VHAL_CHECK(changed.IsOk());
	VHAL_CHECK(changed.Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK_EQ(changed.Value().error, ResultStatus::networkDroppedConnection);
	std::array<uint8, 8> buffer{};
	Result<uint32> read = host.ReceiveTcp(socket, buffer);
	VHAL_CHECK(read.IsErr());
	VHAL_CHECK_EQ(read.Error(), ResultStatus::networkDroppedConnection);
	VHAL_CHECK_EQ(host.CloseTcp(socket), ResultStatus::ok);
}


// AbortTcp in CLOSE-WAIT, after the peer's FIN came first: the RST carries SND.NXT, which is ISS + 1, since nothing of ours went out (RFC 9293
// section 3.10.5). The peer's FIN is at its sequence number 20481 and acknowledges our SYN only.
static void AbortInCloseWaitResetsAtSndNxt() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, MakeSegment(peerPort, localPort, 20481U, localSequence + 1U, static_cast<uint8>(tcpFin | tcpAck), 4096U), 0x0600U)));
	host.Poll();
	VHAL_CHECK_EQ(host.StatusOf(socket).Value().state, TcpIp::TcpState::closeWait);

	std::size_t before = link.SentCount();
	VHAL_CHECK_EQ(host.AbortTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK_EQ(SentFlags(link, before), tcpRst);
	VHAL_CHECK_EQ(SentSequence(link, before), localSequence + 1U);
}


// AbortTcp in FIN-WAIT-1, with three bytes sent and not acknowledged and our FIN sent after them: the RST carries SND.NXT, which is ISS + 1 + 3 + 1,
// the number after our FIN (RFC 9293 section 3.10.5).
static void AbortInFinWait1ResetsAfterOurFin() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	std::array<uint8, 3> three{ 'a', 'b', 'c' };
	VHAL_CHECK_EQ(host.SendTcp(socket, three).Value(), 3U);
	VHAL_CHECK_EQ(host.ShutdownTcp(socket), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(host.StatusOf(socket).Value().state, TcpIp::TcpState::finWait1);

	std::size_t before = link.SentCount();
	VHAL_CHECK_EQ(host.AbortTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK_EQ(SentFlags(link, before), tcpRst);
	VHAL_CHECK_EQ(SentSequence(link, before), localSequence + 5U);
}


// A handle whose slot index is past the table, or which is not valid, is notExist for every call, and it never names a slot.
static void OutOfRangeHandlesAreNotExist() {
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpSocket outOfRange;
	outOfRange.index = 200U;
	outOfRange.generation = 1U;
	VHAL_CHECK(host.StatusOf(outOfRange).IsErr());
	VHAL_CHECK_EQ(host.StatusOf(outOfRange).Error(), ResultStatus::notExist);
	VHAL_CHECK_EQ(host.CloseTcp(outOfRange), ResultStatus::notExist);
	TcpIp::TcpSocket invalid;
	VHAL_CHECK(!invalid.IsValid());
	VHAL_CHECK_EQ(host.AbortTcp(invalid), ResultStatus::notExist);
}


// The builder of the tests of the rings and the window: rings of 536 bytes, the smallest that Tcp() takes.
inline constexpr auto BuildSmallRings() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 536U, 536U);
}


using TcpSmallRingsInterface = TcpIp::Interface<&BuildSmallRings>;


// Opens a connection to a peer whose MAC address is known already: the connect sends the SYN at once, and the SYN is found in the sent log.
static TcpIp::TcpSocket OpenKnownPeer(TcpInterfaceFour& host, SimulatedLink& link, Endpoint remote, uint16& localPort, uint32& localSequence) {
	std::size_t before = link.SentCount();
	Result<TcpIp::TcpSocket> handle = host.ConnectTcp(remote, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(handle.IsOk());
	host.Poll();
	std::size_t syn = before;
	while (syn < link.SentCount() && !(SentIsTcp(link, syn) && SentFlags(link, syn) == tcpSyn)) {
		syn++;
	}

	VHAL_CHECK(syn < link.SentCount());
	localPort = SentSourcePort(link, syn);
	localSequence = SentSequence(link, syn);
	TcpIp::TcpSegment synAck = MakeSegment(remote.port, localPort, 20480U, localSequence + 1U, static_cast<uint8>(tcpSyn | tcpAck), 65535U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, synAck, 0x0510U)));
	host.Poll();
	return handle.Value();
}


// ClearAddress() fails each open connection with networkDroppedConnection and sends nothing for it. A connection that failed before keeps its
// error (a reset from the peer gives connectionReset), and one that closed cleanly keeps ok: both are closed, and the handle still holds them.
static void ClearedAddressFailsOpenConnectionsAndKeepsOthers() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceFour host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 openPort = 0U;
	uint16 resetPort = 0U;
	uint16 closedPort = 0U;
	uint32 openSequence = 0U;
	uint32 resetSequence = 0U;
	uint32 closedSequence = 0U;
	TcpIp::TcpSocket open = OpenScripted(host, link, Endpoint{ addressB, 80U }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, openPort, openSequence);
	TcpIp::TcpSocket reset = OpenKnownPeer(host, link, Endpoint{ addressB, 81U }, resetPort, resetSequence);
	TcpIp::TcpSocket closed = OpenKnownPeer(host, link, Endpoint{ addressB, 82U }, closedPort, closedSequence);
	VHAL_CHECK(open.IsValid() && reset.IsValid() && closed.IsValid());

	TcpIp::TcpSegment resetSegment = MakeSegment(81U, resetPort, 20481U, 0U, tcpRst, 0U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, resetSegment, 0x0501U)));
	host.Poll();
	VHAL_CHECK(host.StatusOf(reset).Value().error == ResultStatus::connectionReset);

	TcpIp::TcpSegment peerFin = MakeSegment(82U, closedPort, 20481U, closedSequence + 1U, static_cast<uint8>(tcpFin | tcpAck), 65535U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, peerFin, 0x0502U)));
	host.Poll();
	VHAL_CHECK_EQ(host.ShutdownTcp(closed), ResultStatus::ok);
	TcpIp::TcpSegment ackOfFin = MakeSegment(82U, closedPort, 20482U, closedSequence + 2U, tcpAck, 65535U);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, ackOfFin, 0x0503U)));
	host.Poll();
	VHAL_CHECK(host.StatusOf(closed).Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK(host.StatusOf(closed).Value().error == ResultStatus::ok);

	std::size_t sent = link.SentCount();
	host.ClearAddress();
	VHAL_CHECK_EQ(link.SentCount(), sent);
	VHAL_CHECK(host.StatusOf(open).Value().error == ResultStatus::networkDroppedConnection);
	VHAL_CHECK(host.StatusOf(open).Value().state == TcpIp::TcpState::closed);
	VHAL_CHECK(host.StatusOf(reset).Value().error == ResultStatus::connectionReset);
	VHAL_CHECK(host.StatusOf(closed).Value().error == ResultStatus::ok);
}


// ShutdownTcp() sends the FIN in the call, after the data queued before it, without a Poll (RFC 9293 section 3.10.4).
static void ShutdownSendsTheFinAtOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	std::size_t before = link.SentCount();
	VHAL_CHECK_EQ(host.ShutdownTcp(socket), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK(SentIsTcp(link, before));
	VHAL_CHECK((SentFlags(link, before) & tcpFin) == tcpFin);
}


// The window of a full ring is opened by ReceiveTcp: the peer's 536 bytes fill the ring, and the delayed ACK waits. Taking the bytes makes the
// window grow by 536, more than the half of the ring and the segment size, so the ACK with the window of 536 goes out in the call itself.
static void ReceiveSendsTheWindowUpdateAtOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpSmallRingsInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	std::array<uint8, 536U> payload{};
	TcpIp::TcpSegment data = MakeSegment(peerPort, localPort, 20481U, localSequence + 1U, static_cast<uint8>(tcpAck | tcpPsh), 65535U);
	data.data = std::span<const uint8>(payload);
	VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, data, 0x0504U)));
	host.Poll();
	std::size_t before = link.SentCount();
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before);

	std::array<uint8, 536U> buffer{};
	Result<uint32> read = host.ReceiveTcp(socket, buffer);
	VHAL_CHECK_EQ(read.Value(), 536U);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK(SentIsTcp(link, before));
	VHAL_CHECK_EQ(SentWindow(link, before), 536U);
	VHAL_CHECK_EQ(SentAcknowledgment(link, before), 20481U + 536U);
}


// A send ring of 536 bytes takes 536 bytes: SendTcp of 2048 bytes is accepted up to the ring's size, and the rest is for the next call.
static void SendRingHoldsTheBuildersSize() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpSmallRingsInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 0U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	std::array<uint8, 2048U> payload{};
	VHAL_CHECK_EQ(host.SendTcp(socket, payload).Value(), 536U);
}


// The builder of the ARP tests: three connections, and two places in the pending table, as the frames waiting for ARP take.
inline constexpr auto BuildThreeConnectionsTwoPending() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(3U).ArpPending(2U);
}


using TcpThreeConnectionsInterface = TcpIp::Interface<&BuildThreeConnectionsTwoPending>;


// The builder of the gateway test: two connections, a UDP socket, and two places in the pending table.
inline constexpr auto BuildConnectionsUdpTwoPending() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).Udp(1U).ArpPending(2U);
}


using TcpConnectionsUdpInterface = TcpIp::Interface<&BuildConnectionsUdpTwoPending>;


// A peer off the subnet is resolved at the gateway: the ARP request asks for the gateway's address (RFC 1122 section 3.3.1). The first SYN takes
// the first place of the pending table. A second connection's SYN to another peer off the subnet takes no place while that one waits (decided
// point 3 of the TCP plan), so the second place is free for a UDP datagram to the same gateway, whose send is ok. The waiting SYNs and the datagram
// go out once the gateway's reply comes.
static void SynWaitingForTheGatewayTakesNoSecondPlace() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpConnectionsUdpInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, addressX), ResultStatus::ok);
	VHAL_CHECK(host.ConnectTcp(Endpoint{ Ipv4Address(10, 0, 0, 1), peerPort }, TcpIp::TcpSocketSettings{}).IsOk());
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	std::span<const uint8> request = link.SentFrame(1U);
	VHAL_CHECK_EQ(static_cast<uint32>(request[38]), 192U);
	VHAL_CHECK_EQ(static_cast<uint32>(request[41]), 50U);

	VHAL_CHECK(host.ConnectTcp(Endpoint{ Ipv4Address(10, 0, 0, 2), peerPort }, TcpIp::TcpSocketSettings{}).IsOk());
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	Result<TcpIp::UdpSocket> socket = host.OpenUdp(0U);
	VHAL_CHECK(socket.IsOk());
	std::array<uint8, 4> data{ 'u', 'd', 'p', '!' };
	VHAL_CHECK(host.SendTo(socket.Value(), Endpoint{ Ipv4Address(10, 0, 0, 3), 9U }, data) == ResultStatus::ok);

	VHAL_CHECK(link.Inject(ArpReplyFrame(macX, addressX, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), 2U);
	VHAL_CHECK_EQ(link.SentCount(), 5U);
}


// A live entry of the ARP cache is used at once: after the peer's reply at 1800 ms, a connection at 2000 ms sends its SYN in the connect, and the
// use renews the entry for 300 s from 2000 ms. At 301999 ms the entry is still live, so a connection sends its SYN at once too.
static void LiveCacheEntryIsUsedAtOnce() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpThreeConnectionsInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{}).IsOk());
	simulatedNowMs = 1800U;
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), 1U);

	simulatedNowMs = 2000U;
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, 81U }, TcpIp::TcpSocketSettings{}).IsOk());
	VHAL_CHECK_EQ(CountSentTcp(link), 2U);

	simulatedNowMs = 301999U;
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, 82U }, TcpIp::TcpSocketSettings{}).IsOk());
	VHAL_CHECK_EQ(CountSentTcp(link), 3U);
}


// An entry that has lived its lifetime is not used: 300 s after the reply at 1800 ms, at 302001 ms, a connection's SYN waits for a new reply, and
// only the ARP request goes out.
static void ExpiredCacheEntryIsNotUsed() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpThreeConnectionsInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, peerPort }, TcpIp::TcpSocketSettings{}).IsOk());
	simulatedNowMs = 1800U;
	VHAL_CHECK(link.Inject(ArpReplyFrame(macB, addressB, macA, addressA)) == ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(CountSentTcp(link), 1U);

	simulatedNowMs = 302001U;
	std::size_t before = link.SentCount();
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, 81U }, TcpIp::TcpSocketSettings{}).IsOk());
	VHAL_CHECK_EQ(CountSentTcp(link), 1U);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
}


// The builder of the largest-ring test: rings of 65535 bytes in both directions.
inline constexpr auto BuildLargestRings() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 65535U, 65535U);
}


using TcpLargestRingsInterface = TcpIp::Interface<&BuildLargestRings>;


// The payload of the largest-ring test: 65535 bytes, kept out of the stack.
static std::array<uint8, 65535U> largestPayload{};


// Rings of 65535 bytes carry a send of 65535 bytes to the end. The output of each call ends at the window it has, and each ACK that the peer sends
// opens it again: the test acknowledges what is out, round by round, until the send ring is empty (writable is 65535). The first two rounds send
// at least two segments each, since the window grows with every acknowledgment (RFC 5681 section 3.1).
static void LargestRingsSendEverything() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpLargestRingsInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	uint16 localPort = 0U;
	uint32 localSequence = 0U;
	TcpIp::TcpSocket socket = OpenScripted(host, link, Endpoint{ addressB, peerPort }, macB, 20480U, 65535U, 1460U, TcpIp::TcpSocketSettings{}, localPort, localSequence);
	VHAL_CHECK(socket.IsValid());
	VHAL_CHECK_EQ(host.SendTcp(socket, largestPayload).Value(), 65535U);

	for (uint32 round = 0U; round < 400U; round++) {
		if (host.StatusOf(socket).Value().writable == 65535U) {
			break;
		}

		std::size_t last = link.SentCount() - 1U;
		uint32 highest = SentSequence(link, last) + static_cast<uint32>(ReadBe16(link.SentFrame(last), 16U) - 40U);
		std::size_t before = link.SentCount();
		VHAL_CHECK(Deliver(link, PeerSegment(macB, macA, addressB, addressA, MakeSegment(peerPort, localPort, 20481U, highest, tcpAck, 65535U), 0x0520U)));
		host.Poll();
		if (round < 2U) {
			VHAL_CHECK(link.SentCount() - before >= 3U);
		}
	}

	VHAL_CHECK_EQ(host.StatusOf(socket).Value().writable, 65535U);
}


int main() {
	LargestRingsSendEverything();
	ClearedAddressFailsOpenConnectionsAndKeepsOthers();
	ShutdownSendsTheFinAtOnce();
	ReceiveSendsTheWindowUpdateAtOnce();
	SendRingHoldsTheBuildersSize();
	SynWaitingForTheGatewayTakesNoSecondPlace();
	LiveCacheEntryIsUsedAtOnce();
	ExpiredCacheEntryIsNotUsed();
	AbortInCloseWaitResetsAtSndNxt();
	AbortInFinWait1ResetsAfterOurFin();
	OutOfRangeHandlesAreNotExist();
	FourConnectionsToOneRemoteEnd();
	FailedConnectionKeepsItsErrorUntilClosed();
	CloseTcpInEachState();
	AbortSendsOneResetAndFreesTheSlot();
	ArpAnsweringLateSendsTheSynOnce();
	ArpNeverAnsweringEndsAtTheConnectTimeout();
	ChangedAddressFailsEveryConnection();
	return VhalCheck::Finish("TestInterfaceTcpSlots");
}
