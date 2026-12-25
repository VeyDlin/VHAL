#include "ScriptedPeerLink.h"
#include "TickingClock.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


// The SocketAdapter port over our stack, with a scripted peer on the far end of the link. The clock moves one millisecond at each reading, so a
// wait with a timeout ends, and the peer answers inside the port's wait. Each test starts from a new stack, so no state carries over.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildPortStack() {
	return TcpIp::InterfaceBuilder().Clock<&TickingNowMs>().Random<&TcpTestRandom>().Tcp(1U).Udp(2U).ArpPending(2U);
}


using PortStack = TcpIp::Interface<&BuildPortStack>;
using PortRunner = CooperativeRunner<PortStack>;
using PlainPort = SocketPort<PortRunner>;
using NamedPort = SocketPort<PortRunner, TcpIp::DnsClient<PortStack>>;


// The peer's rules. The captured bytes are the data the client sent, in order.
std::array<uint8, 16384> captured{};
uint32 capturedLength = 0U;
uint32 dnsQueries = 0U;
// The DNS answer goes out for the query with this number (1 is the first); 0 never answers.
uint32 dnsAnswerFromQuery = 1U;
// The response code of the DNS answer: 0 is an address, 3 is NXDOMAIN.
uint8 dnsResponseCode = 0U;


void AnswerSynWithSynAck(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn | tcpAck, {});
	}
}


void RefuseSynWithReset(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpRst | tcpAck, {});
	}
}


// A simultaneous open that then stays silent: a bare SYN makes the client go to SYN-RECEIVED, and its SYN,ACK is not answered.
void SimultaneousOpenThenSilence(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn, {});
	}
}


// The flags of the last segment that the stack sent, with the simultaneous open of SimultaneousOpenThenSilence: the bare SYN is answered, and the
// stack's SYN,ACK is not.
uint8 lastSeenFlags = 0U;


void SimultaneousOpenRecordsLastFlags(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	lastSeenFlags = seen.flags;
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn, {});
	}
}


// Takes the data of each segment into captured, and does not acknowledge it. The SYN is answered as the others.
void CaptureWithoutAcknowledgment(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn | tcpAck, {});
		return;
	}

	for (std::size_t index = 0U; index < seen.data.size() && capturedLength < captured.size(); index++) {
		captured[capturedLength] = seen.data[index];
		capturedLength++;
	}
}


// Takes the data of each segment into captured, and acknowledges it. The SYN is answered as well.
void CaptureAndAcknowledge(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn | tcpAck, {});
		return;
	}

	for (std::size_t index = 0U; index < seen.data.size() && capturedLength < captured.size(); index++) {
		captured[capturedLength] = seen.data[index];
		capturedLength++;
	}

	if (!seen.data.empty()) {
		peer.Reply(tcpAck, {});
	}
}


// Answers each data segment with a reset.
void ResetOnData(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn | tcpAck, {});
	} else if (!seen.data.empty()) {
		peer.Reply(tcpRst | tcpAck, {});
	}
}


// The DNS server of the peer: the answer is the peer's own address (addressB), in the response code of dnsResponseCode.
void AnswerDnsQuery(ScriptedPeerLink& peer, uint16 sourcePort, uint16 destinationPort, std::span<const uint8> query) {
	if (destinationPort != 53U || query.size() < 12U) {
		return;
	}

	dnsQueries++;
	if (dnsAnswerFromQuery == 0U || dnsQueries != dnsAnswerFromQuery) {
		return;
	}

	std::array<uint8, 64> response{};
	response[0] = query[0];
	response[1] = query[1];
	response[2] = 0x81U;
	response[3] = static_cast<uint8>(0x80U | dnsResponseCode);
	response[5] = 1U;
	std::size_t length = 12U;
	for (std::size_t index = 12U; index < query.size(); index++) {
		response[length] = query[index];
		length++;
	}

	if (dnsResponseCode == 0U) {
		response[7] = 1U;
		const std::array<uint8, 16> answer = {
			0xC0U, 0x0CU, 0x00U, 0x01U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U, 0x3CU, 0x00U, 0x04U,
			addressB.bytes[0], addressB.bytes[1], addressB.bytes[2], addressB.bytes[3]
		};
		for (std::size_t index = 0U; index < answer.size(); index++) {
			response[length] = answer[index];
			length++;
		}
	}

	peer.ReplyDatagram(53U, sourcePort, std::span<const uint8>(response.data(), length));
}


struct Rig {
	ScriptedPeerLink link{ macA };
	PortStack stack{ link };
	PortRunner runner{ stack };
	TcpIp::DnsClient<PortStack> resolver{ stack, &TcpTestRandom };
	PlainPort plain{ runner };
	NamedPort named{ runner, resolver };


	Rig() {
		VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		resolver.SetServers(addressB, std::nullopt);
	}
};


// A runner for the peer that takes a little from time to time, as a slow reader does: while the port waits, the peer advertises a window of 1072
// bytes (two full segments of 536, so the sender does not hold back for silly window avoidance) every 300 ms, and closes it again at once. It wraps the cooperative runner, so the stack is polled as usual.
class DrippingRunner {
public:
	using StackType = PortStack;
	static constexpr bool HasOwnThread = false;


private:
	CooperativeRunner<PortStack> inner;
	ScriptedPeerLink& peer;
	uint32 lastDripMs;


public:
	DrippingRunner(PortStack& stack, ScriptedPeerLink& link) : inner(stack), peer(link), lastDripMs(tickingNowMs) {
	}


	template <typename Function>
	auto Call(Function function) {
		return inner.Call(function);
	}


	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		return inner.Wait(timeoutMs, [this, &condition](PortStack& stack) -> bool {
			Drip();
			return condition(stack);
		});
	}


private:
	void Drip() {
		if (tickingNowMs - lastDripMs < 300U) {
			return;
		}

		lastDripMs = tickingNowMs;
		peer.SetWindow(1072U);
		peer.Reply(tcpAck, {});
		peer.SetWindow(0U);
	}
};


struct DripRig {
	ScriptedPeerLink link{ macA };
	PortStack stack{ link };
	DrippingRunner runner{ stack, link };
	SocketPort<DrippingRunner> port{ runner };


	DripRig() {
		VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	}
};


// The peer advertises a zero window, and the stack takes it in at one poll: from then on it sends nothing until the window opens.
void AdvertiseZeroWindow(Rig& rig) {
	rig.link.SetWindow(0U);
	rig.link.Reply(tcpAck, {});
	static_cast<void>(rig.runner.Wait(0U, [](PortStack& stack) -> bool {
		static_cast<void>(stack);
		return true;
	}));
}


SocketAdapter::Parameters ParametersWithTimeout(uint32 connectTimeoutMs) {
	SocketAdapter::Parameters parameters;
	parameters.connectTimeoutMs = connectTimeoutMs;
	return parameters;
}


void ResetPeerState() {
	tickingNowMs = 1000U;
	capturedLength = 0U;
	dnsQueries = 0U;
	dnsAnswerFromQuery = 1U;
	dnsResponseCode = 0U;
}


}


// The statuses of Open that come before any packet: a host that is empty or missing, a port of 0, a connect timeout of 0, and the protocols
// that this port does not serve. Each one leaves the port unconnected.
static void OpenRefusesInvalidArgumentsAndOtherProtocols() {
	ResetPeerState();
	Rig rig;
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(500U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.plain.Open(nullptr, 80U), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(rig.plain.Open("", 80U), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 0U), ResultStatus::invalidParameter);
	VHAL_CHECK(!rig.plain.IsOpen());

	SocketAdapter::Parameters udp = ParametersWithTimeout(500U);
	udp.protocol = SocketAdapter::Protocol::Udp;
	VHAL_CHECK_EQ(rig.plain.SetParameters(udp), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::notSupported);

	SocketAdapter::Parameters tls = ParametersWithTimeout(500U);
	tls.protocol = SocketAdapter::Protocol::Tls;
	VHAL_CHECK_EQ(rig.plain.SetParameters(tls), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::notSupported);

	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(0U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::invalidParameter);
	VHAL_CHECK(!rig.plain.IsOpen());

	// The connect timeout is at most MaximumTcpIntervalMs, which ConnectTcp takes too: one more is refused here, before any connection.
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(TcpIp::MaximumTcpIntervalMs + 1U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::invalidParameter);
	VHAL_CHECK(!rig.plain.IsOpen());
}


// A dotted address connects with no resolver. The peer answers the SYN, the port is open, and GetPeer names the server.
static void OpenToDottedAddressConnectsAndReportsThePeer() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
	VHAL_CHECK(rig.plain.IsOpen());
	Result<Endpoint> peer = rig.plain.GetPeer();
	VHAL_CHECK(peer.IsOk());
	VHAL_CHECK(peer.Value() == (Endpoint{ addressB, 80U }));
	VHAL_CHECK_EQ(rig.plain.Close(), ResultStatus::ok);
	VHAL_CHECK(!rig.plain.IsOpen());
}


// A name with no resolver is notSupported. The literal form needs no resolver and is answered as it is.
static void NameWithoutResolverIsNotSupported() {
	ResetPeerState();
	Rig rig;
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.plain.Open("server.test", 80U), ResultStatus::notSupported);
	VHAL_CHECK_EQ(rig.plain.Resolve("server.test").Error(), ResultStatus::notSupported);
	VHAL_CHECK(rig.plain.Resolve("192.168.1.1").Value() == addressB);
}


// A peer that answers the SYN with a reset refuses the connection: noConnection, the port is not open, and the slot is free, so the next open
// with an answering peer succeeds at once on the one connection of the stack.
static void RefusedConnectionIsNoConnectionAndFreesTheSlot() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(RefuseSynWithReset);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::noConnection);
	VHAL_CHECK(!rig.plain.IsOpen());

	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
}


// A silent peer makes Open time out at the connect timeout on the stack's clock, and the slot is free afterwards.
static void SilentPeerTimesOutAtTheConnectTimeoutAndFreesTheSlot() {
	ResetPeerState();
	Rig rig;
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(500U)), ResultStatus::ok);

	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs - start >= 500U);
	VHAL_CHECK(tickingNowMs - start < 1000U);
	VHAL_CHECK(!rig.plain.IsOpen());

	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
}


// The open waits for the end of the handshake, and not for the first state that is not SYN-SENT: after a simultaneous open the connection is in
// SYN-RECEIVED, which the handshake has not ended, so the open waits to its connect timeout and does not report ok.
static void OpenWaitsOutASimultaneousOpenUntilItsTimeout() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(SimultaneousOpenThenSilence);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(500U)), ResultStatus::ok);

	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs - start >= 500U);
	VHAL_CHECK(!rig.plain.IsOpen());
}


// AbortHandle aborts a connection that the open gave up on. A simultaneous open that times out is in SYN-RECEIVED, and an abort there sends a
// reset (RFC 9293 section 3.10.5), so the peer's last segment is the RST and not the FIN of a close.
static void TimedOutSimultaneousOpenIsAbortedWithAReset() {
	ResetPeerState();
	Rig rig;
	lastSeenFlags = 0U;
	rig.link.SetTcpRule(SimultaneousOpenRecordsLastFlags);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(500U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::timeout);
	VHAL_CHECK_EQ(lastSeenFlags, tcpRst);
}


// The port's connection has noDelay (RFC 9293 section 3.7.4 lets the application turn the Nagle rule off): the second small write goes out while the
// first one is not acknowledged. The peer captures the bytes and does not answer them.
static void PortSendsSmallWritesWithoutWaitingForAnAck() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(CaptureWithoutAcknowledgment);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);

	std::array<uint8, 1U> first{ 'a' };
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(first.data(), 1U), ResultStatus::ok);
	static_cast<void>(rig.runner.Wait(50U, [](PortStack&) -> bool {
		return false;
	}));
	VHAL_CHECK_EQ(capturedLength, 1U);

	std::array<uint8, 1U> second{ 'b' };
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(second.data(), 1U), ResultStatus::ok);
	static_cast<void>(rig.runner.Wait(50U, [](PortStack&) -> bool {
		return false;
	}));
	VHAL_CHECK_EQ(capturedLength, 2U);
}


// The connect deadline holds across the wrap of the clock: the open starts 500 ms before the wrap, and its timeout is 1000 ms.
static void OpenDeadlineHoldsAcrossTheClockWrap() {
	ResetPeerState();
	tickingNowMs = 0xFFFFFE0CU;
	Rig rig;
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(1000U)), ResultStatus::ok);

	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs < start);
	VHAL_CHECK(tickingNowMs - start >= 1000U);
}


// A name is resolved through the DNS client, and the connection goes to the address of the answer.
static void OpenByNameResolvesThroughTheDnsClient() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	rig.link.SetUdpRule(AnswerDnsQuery);
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.named.Open("server.test", 80U), ResultStatus::ok);
	VHAL_CHECK_EQ(dnsQueries, 1U);
	Result<Endpoint> peer = rig.named.GetPeer();
	VHAL_CHECK(peer.IsOk());
	VHAL_CHECK(peer.Value() == (Endpoint{ addressB, 80U }));
}


// A name that the DNS server does not know ends the open with notFound, as a failed resolution does in the host port.
static void OpenByUnknownNameIsNotFound() {
	ResetPeerState();
	Rig rig;
	rig.link.SetUdpRule(AnswerDnsQuery);
	dnsResponseCode = 3U;
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.named.Open("missing.test", 80U), ResultStatus::notFound);
	VHAL_CHECK(!rig.named.IsOpen());
}


// A silent DNS server ends the open at the connect timeout, which covers the resolution. The port cancels that resolution, so the next open
// with a name starts at once, and it succeeds when the server answers.
static void SilentResolverTimesOutAndTheNextNameSucceeds() {
	ResetPeerState();
	dnsAnswerFromQuery = 0U;
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	rig.link.SetUdpRule(AnswerDnsQuery);
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(2000U)), ResultStatus::ok);

	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.named.Open("server.test", 80U), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs - start >= 2000U);
	VHAL_CHECK(tickingNowMs - start < 3000U);
	VHAL_CHECK(rig.resolver.GetState() == TcpIp::DnsState::idle);

	dnsQueries = 0U;
	dnsAnswerFromQuery = 1U;
	VHAL_CHECK_EQ(rig.named.Open("server.test", 80U), ResultStatus::ok);
	VHAL_CHECK(rig.named.GetPeer().Value() == (Endpoint{ addressB, 80U }));
}


// The same after a silent Resolve: the cancelled resolution does not hold the resolver, so the next Resolve answers.
static void SilentResolveIsCancelledAndTheNextResolveAnswers() {
	ResetPeerState();
	dnsAnswerFromQuery = 0U;
	Rig rig;
	rig.link.SetUdpRule(AnswerDnsQuery);
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(1000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.named.Resolve("server.test").Error(), ResultStatus::timeout);
	VHAL_CHECK(rig.resolver.GetState() == TcpIp::DnsState::idle);

	dnsQueries = 0U;
	dnsAnswerFromQuery = 1U;
	Result<Ipv4Address> address = rig.named.Resolve("server.test");
	VHAL_CHECK(address.IsOk());
	VHAL_CHECK(address.Value() == addressB);
}


// A resolver that another user's resolution runs gives busy, and the port neither waits for that resolution nor cancels it.
static void ResolverBusyWithAnotherResolutionIsNotCancelled() {
	ResetPeerState();
	dnsAnswerFromQuery = 0U;
	Rig rig;
	rig.link.SetUdpRule(AnswerDnsQuery);
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(1000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.resolver.Start("other.test"), ResultStatus::ok);
	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.named.Open("server.test", 80U), ResultStatus::busy);
	VHAL_CHECK(tickingNowMs - start < 10U);
	VHAL_CHECK(rig.resolver.GetState() == TcpIp::DnsState::resolving);
	rig.resolver.Cancel();
}


// The resolution counts against the connect timeout: the answer comes on the second query, about a second after the first, so the connect
// gets what is left of 1500 ms, and the open ends at 1500 ms, not at 1000 ms of resolution plus 1500 ms of connect.
static void ResolutionTimeCountsAgainstTheConnectTimeout() {
	ResetPeerState();
	dnsAnswerFromQuery = 2U;
	Rig rig;
	rig.link.SetUdpRule(AnswerDnsQuery);
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(1500U)), ResultStatus::ok);

	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.named.Open("server.test", 80U), ResultStatus::timeout);
	VHAL_CHECK_EQ(dnsQueries, 2U);
	VHAL_CHECK(tickingNowMs - start >= 1500U);
	VHAL_CHECK(tickingNowMs - start < 2000U);
}


// Resolve alone uses the connect timeout as its limit, and a silent resolver ends it at that limit.
static void ResolveUsesTheConnectTimeoutAsItsLimit() {
	ResetPeerState();
	dnsAnswerFromQuery = 0U;
	Rig rig;
	rig.link.SetUdpRule(AnswerDnsQuery);
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(1000U)), ResultStatus::ok);

	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.named.Resolve("server.test").Error(), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs - start >= 1000U);
	VHAL_CHECK(tickingNowMs - start < 2000U);
}


// Resolve of a name returns the address of the DNS answer.
static void ResolveReturnsTheAddressOfTheAnswer() {
	ResetPeerState();
	Rig rig;
	rig.link.SetUdpRule(AnswerDnsQuery);
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);

	Result<Ipv4Address> address = rig.named.Resolve("server.test");
	VHAL_CHECK(address.IsOk());
	VHAL_CHECK(address.Value() == addressB);
}


// Write sends every byte, in order, and the peer's acknowledgments let the call return.
static void WriteSendsEveryByteInOrder() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(CaptureAndAcknowledge);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);

	std::array<uint8, 100> data{};
	for (std::size_t index = 0U; index < data.size(); index++) {
		data[index] = static_cast<uint8>(index * 3U + 1U);
	}

	VHAL_CHECK_EQ(rig.plain.WriteByteArray(data.data(), static_cast<uint32>(data.size())), ResultStatus::ok);
	VHAL_CHECK_EQ(capturedLength, 100U);
	for (std::size_t index = 0U; index < data.size(); index++) {
		VHAL_CHECK_EQ(captured[index], data[index]);
	}
}


// A write of 8 KB through a ring of 2 KB: the peer reads slowly, advertising 1 KB at each acknowledgment. The call returns once every byte is
// in the ring, which is before the peer has them: the loop then polls until the peer has all 8 KB, so the window and the ring work together.
static void WriteLargerThanTheRingCompletesWithASlowReader() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(CaptureAndAcknowledge);
	rig.link.SetWindow(1024U);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);

	std::array<uint8, 8192> data{};
	for (std::size_t index = 0U; index < data.size(); index++) {
		data[index] = static_cast<uint8>(index * 7U + 5U);
	}

	VHAL_CHECK_EQ(rig.plain.WriteByteArray(data.data(), static_cast<uint32>(data.size())), ResultStatus::ok);
	VHAL_CHECK(rig.runner.Wait(5000U, [](PortStack& stack) -> bool {
		static_cast<void>(stack);
		return capturedLength == 8192U;
	}));
	VHAL_CHECK_EQ(capturedLength, 8192U);
	for (std::size_t index = 0U; index < 8192U; index++) {
		VHAL_CHECK_EQ(captured[index], data[index]);
	}
}


// The deadline of one Write is the I/O timeout from its start. The peer takes 1072 bytes every 300 ms, so the ring takes bytes all the time, and
// the write must still end at its timeout, not run on as long as the peer keeps taking bytes. The 16 KB take about 4 s, far above the 1 s timeout.
static void WriteDeadlineDoesNotRestartWhenThePeerTakesALittle() {
	ResetPeerState();
	DripRig rig;
	rig.link.SetTcpRule(CaptureAndAcknowledge);
	VHAL_CHECK_EQ(rig.port.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.port.Open("192.168.1.1", 80U), ResultStatus::ok);
	rig.link.SetWindow(0U);
	rig.port.SetIoTimeout(1000U);

	std::array<uint8, 16384> data{};
	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.port.WriteByteArray(data.data(), 16384U), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs - start >= 1000U);
	VHAL_CHECK(tickingNowMs - start < 2000U);
}


// A peer that never opens its window: the write fills the ring and then times out at the I/O timeout, on the stack's clock.
static void WriteToAPeerThatDoesNotReadTimesOut() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(CaptureAndAcknowledge);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
	AdvertiseZeroWindow(rig);
	rig.plain.SetIoTimeout(300U);

	std::array<uint8, 8192> data{};
	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(data.data(), static_cast<uint32>(data.size())), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs - start >= 300U);
}


// A peer that resets the connection on the data: the next write returns writeError, because the stack holds the reset.
static void WriteAfterAResetIsWriteError() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(ResetOnData);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);

	std::array<uint8, 100> data{};
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(data.data(), 100U), ResultStatus::ok);
	VHAL_CHECK(rig.runner.Wait(0U, [](PortStack& stack) -> bool {
		static_cast<void>(stack);
		return true;
	}));
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(data.data(), 100U), ResultStatus::writeError);
}


// The peer's bytes come first, then connectionClosed after its FIN, once the bytes are taken.
static void ReadReturnsThePeersBytesThenConnectionClosed() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);

	std::array<uint8, 5> hello = { 'h', 'e', 'l', 'l', 'o' };
	rig.link.Reply(tcpAck | tcpPsh, std::span<const uint8>(hello));
	rig.link.Reply(tcpFin | tcpAck, {});

	std::array<uint8, 16> buffer{};
	Result<uint32> first = rig.plain.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(first.Value(), 5U);
	for (std::size_t index = 0U; index < hello.size(); index++) {
		VHAL_CHECK_EQ(buffer[index], hello[index]);
	}

	VHAL_CHECK_EQ(rig.plain.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size())).Error(), ResultStatus::connectionClosed);
}


// A read with nothing to take times out at the I/O timeout, on the stack's clock.
static void ReadTimesOutWhenNothingArrives() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
	rig.plain.SetIoTimeout(300U);

	std::array<uint8, 8> buffer{};
	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.plain.ReadByteArray(buffer.data(), 8U).Error(), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs - start >= 300U);
}


// With an I/O timeout of 0 a read returns timeout at once, and it does not wait.
static void ReadWithZeroIoTimeoutDoesNotWait() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
	rig.plain.SetIoTimeout(0U);

	std::array<uint8, 8> buffer{};
	uint32 start = tickingNowMs;
	VHAL_CHECK_EQ(rig.plain.ReadByteArray(buffer.data(), 8U).Error(), ResultStatus::timeout);
	VHAL_CHECK(tickingNowMs - start < 10U);
}


// A read with an I/O timeout of 0 polls the stack once, so a segment that has come is taken; with nothing come, it returns timeout.
static void ReadWithZeroIoTimeoutPollsOnceAndTakesWhatArrived() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);

	std::array<uint8, 3> abc = { 'a', 'b', 'c' };
	rig.link.Reply(tcpAck | tcpPsh, std::span<const uint8>(abc));
	rig.plain.SetIoTimeout(0U);

	std::array<uint8, 8> buffer{};
	Result<uint32> first = rig.plain.ReadByteArray(buffer.data(), 8U);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(first.Value(), 3U);
	VHAL_CHECK_EQ(buffer[0], static_cast<uint8>('a'));
	VHAL_CHECK_EQ(rig.plain.ReadByteArray(buffer.data(), 8U).Error(), ResultStatus::timeout);
}


// A write that finds no room polls once before it may say timeout, also when its deadline has passed already. The ring is full, and the peer's
// window update is in the link's queue, not yet taken: the write takes it in its one poll and completes.
static void WriteWithoutRoomPollsOnceBeforeItTimesOut() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(CaptureAndAcknowledge);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
	AdvertiseZeroWindow(rig);

	std::array<uint8, 2048> fill{};
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(fill.data(), 2048U), ResultStatus::ok);
	rig.link.SetWindow(65535U);
	rig.link.Reply(tcpAck, {});
	rig.plain.SetIoTimeout(1U);

	std::array<uint8, 2048> more{};
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(more.data(), 2048U), ResultStatus::ok);
}


// The bytes that came before a reset are delivered first, and the next read reports readError.
static void ReadDeliversBytesBeforeAResetAndThenReadError() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);

	std::array<uint8, 3> abc = { 'a', 'b', 'c' };
	rig.link.Reply(tcpAck | tcpPsh, std::span<const uint8>(abc));
	rig.link.Reply(tcpRst | tcpAck, {});

	std::array<uint8, 16> buffer{};
	Result<uint32> first = rig.plain.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(first.Value(), 3U);
	VHAL_CHECK_EQ(buffer[0], static_cast<uint8>('a'));
	VHAL_CHECK_EQ(buffer[2], static_cast<uint8>('c'));
	VHAL_CHECK_EQ(rig.plain.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size())).Error(), ResultStatus::readError);
}


// The statuses of the data calls around the connection: noInit before the open and after the close, invalidParameter for a read of size 0.
static void DataCallsFollowTheContractAroundOpenAndClose() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);

	std::array<uint8, 8> buffer{};
	VHAL_CHECK_EQ(rig.plain.ReadByteArray(buffer.data(), 8U).Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(buffer.data(), 8U), ResultStatus::noInit);
	VHAL_CHECK_EQ(rig.plain.GetPeer().Error(), ResultStatus::noConnection);

	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.ReadByteArray(buffer.data(), 0U).Error(), ResultStatus::invalidParameter);

	VHAL_CHECK_EQ(rig.plain.Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.ReadByteArray(buffer.data(), 8U).Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(buffer.data(), 8U), ResultStatus::noInit);
}


// Close lets the connection go, and what is in the send ring still goes out while the loop polls: the peer's window is 0 at the write, so the
// 100 bytes wait in the ring, and after Close the window opens and the polls send them.
static void CloseSendsTheRingWhileTheLoopPolls() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(CaptureAndAcknowledge);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
	AdvertiseZeroWindow(rig);

	std::array<uint8, 100> data{};
	for (std::size_t index = 0U; index < data.size(); index++) {
		data[index] = static_cast<uint8>(index + 9U);
	}

	VHAL_CHECK_EQ(rig.plain.WriteByteArray(data.data(), 100U), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(capturedLength, 0U);

	rig.link.SetWindow(65535U);
	rig.link.Reply(tcpAck, {});
	for (uint32 turn = 0U; turn < 200U && capturedLength < 100U; turn++) {
		static_cast<void>(rig.runner.Wait(0U, [](PortStack& stack) -> bool {
			static_cast<void>(stack);
			return true;
		}));
	}

	VHAL_CHECK_EQ(capturedLength, 100U);
	for (std::size_t index = 0U; index < data.size(); index++) {
		VHAL_CHECK_EQ(captured[index], data[index]);
	}
}


// Deinitialization closes the connection and refuses every later call with noInit.
static void DeinitializationClosesTheConnection() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);

	VHAL_CHECK_EQ(rig.plain.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK(!rig.plain.IsOpen());
	std::array<uint8, 8> buffer{};
	VHAL_CHECK_EQ(rig.plain.WriteByteArray(buffer.data(), 8U), ResultStatus::noInit);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::noInit);
}


// SetParameters on an open port closes its connection first (SocketPort::Initialization): the port holds nothing open after it.
static void SetParametersClosesTheOpenConnection() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::ok);
	VHAL_CHECK(rig.plain.IsOpen());

	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(5000U)), ResultStatus::ok);
	VHAL_CHECK(!rig.plain.IsOpen());
}


// Resolve refuses a connect timeout of 0 with invalidParameter, as Open does, and asks no DNS query for it (SocketPort::Resolve).
static void ResolveRefusesAZeroConnectTimeout() {
	ResetPeerState();
	Rig rig;
	rig.link.SetUdpRule(AnswerDnsQuery);
	VHAL_CHECK_EQ(rig.named.SetParameters(ParametersWithTimeout(0U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.named.Resolve("server.test").Error(), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(dnsQueries, 0U);
}


// A connect whose budget is spent before it starts is a timeout (SocketPort::Connect). The clock moves 1 ms at each reading, so a budget of 1 ms
// is gone when the connect is asked for its remaining time.
static void ConnectWithASpentBudgetTimesOut() {
	ResetPeerState();
	Rig rig;
	rig.link.SetTcpRule(AnswerSynWithSynAck);
	VHAL_CHECK_EQ(rig.plain.SetParameters(ParametersWithTimeout(1U)), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.plain.Open("192.168.1.1", 80U), ResultStatus::timeout);
	VHAL_CHECK(!rig.plain.IsOpen());
}


int main() {
	SetParametersClosesTheOpenConnection();
	ResolveRefusesAZeroConnectTimeout();
	ConnectWithASpentBudgetTimesOut();
	OpenRefusesInvalidArgumentsAndOtherProtocols();
	OpenToDottedAddressConnectsAndReportsThePeer();
	NameWithoutResolverIsNotSupported();
	RefusedConnectionIsNoConnectionAndFreesTheSlot();
	SilentPeerTimesOutAtTheConnectTimeoutAndFreesTheSlot();
	OpenWaitsOutASimultaneousOpenUntilItsTimeout();
	TimedOutSimultaneousOpenIsAbortedWithAReset();
	OpenDeadlineHoldsAcrossTheClockWrap();
	OpenByNameResolvesThroughTheDnsClient();
	OpenByUnknownNameIsNotFound();
	SilentResolverTimesOutAndTheNextNameSucceeds();
	SilentResolveIsCancelledAndTheNextResolveAnswers();
	ResolverBusyWithAnotherResolutionIsNotCancelled();
	ResolutionTimeCountsAgainstTheConnectTimeout();
	ResolveUsesTheConnectTimeoutAsItsLimit();
	ResolveReturnsTheAddressOfTheAnswer();
	WriteSendsEveryByteInOrder();
	PortSendsSmallWritesWithoutWaitingForAnAck();
	WriteLargerThanTheRingCompletesWithASlowReader();
	WriteToAPeerThatDoesNotReadTimesOut();
	WriteDeadlineDoesNotRestartWhenThePeerTakesALittle();
	WriteAfterAResetIsWriteError();
	ReadReturnsThePeersBytesThenConnectionClosed();
	ReadTimesOutWhenNothingArrives();
	ReadWithZeroIoTimeoutDoesNotWait();
	ReadDeliversBytesBeforeAResetAndThenReadError();
	ReadWithZeroIoTimeoutPollsOnceAndTakesWhatArrived();
	WriteWithoutRoomPollsOnceBeforeItTimesOut();
	DataCallsFollowTheContractAroundOpenAndClose();
	CloseSendsTheRingWhileTheLoopPolls();
	DeinitializationClosesTheConnection();
	return VhalCheck::Finish("TestSocketPort");
}
