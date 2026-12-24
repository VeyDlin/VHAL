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


int main() {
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
