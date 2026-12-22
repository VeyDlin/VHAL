#include "DhcpServerTestSupport.h"
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The leases of the DHCP server on a simulated wire: the choice of an address (RFC 2131 section 4.3.1), the offer's hold of 30 seconds, the renewal
// and its expiry, the infinite lease, the clock that wraps (the interface's clock wraps after 49.7 days, and a lease runs across it), sixty days of
// renewals, a restart with and without authority, and the counters. The times are the simulated clock's, in milliseconds.
using namespace DhcpServerTest;
using namespace InterfaceTest;


// The choice of an address (RFC 2131 section 4.3.1): the client's own binding, then the requested address when it is free, then an address never
// used, then the free address whose hold ended first. A client that gets no address gets no answer. The times are spread so that each rule decides
// one DISCOVER.
static void TestChoiceOrderAndFullPool() {
	simulatedNowMs = 0U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	VHAL_CHECK(Bind(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));

	simulatedNowMs = 10000U;
	ClientMessage requestAddress;
	requestAddress.type = typeDiscover;
	requestAddress.hardware = macX;
	requestAddress.hasRequested = true;
	requestAddress.requested = Ipv4Address(192U, 168U, 1U, 102U);
	VHAL_CHECK(InjectClientMessage(link, requestAddress));
	ServeStep(host, server);
	VHAL_CHECK(ReplyMessageOf(LastSent(link)).yourAddress == Ipv4Address(192U, 168U, 1U, 102U));
	ClientMessage takeIt;
	takeIt.type = typeRequest;
	takeIt.hardware = macX;
	takeIt.hasRequested = true;
	takeIt.requested = Ipv4Address(192U, 168U, 1U, 102U);
	takeIt.hasServer = true;
	takeIt.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, takeIt));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);

	simulatedNowMs = 20000U;
	VHAL_CHECK(Bind(link, host, server, macC) == Ipv4Address(192U, 168U, 1U, 101U));

	simulatedNowMs = 30000U;
	VHAL_CHECK(Bind(link, host, server, macD) == Ipv4Address(192U, 168U, 1U, 103U));

	simulatedNowMs = 35000U;
	std::size_t sentFull = link.SentCount();
	ClientMessage late;
	late.type = typeDiscover;
	late.hardware = macE;
	VHAL_CHECK(InjectClientMessage(link, late));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), sentFull);
	VHAL_CHECK_EQ(server.GetStatistics().discoversWithoutAddress, 1U);

	simulatedNowMs = 3601000U;
	VHAL_CHECK(OfferedAddress(link, host, server, macE) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK_EQ(leaseEvents, 5U);
	VHAL_CHECK(!leaseActive[4]);
	VHAL_CHECK(leaseAddress[4] == Ipv4Address(192U, 168U, 1U, 100U));
}


// A client whose lease ended gets the same address back from its binding, even when another address is free (RFC 2131 section 4.3.1).
static void TestReturningClientGetsItsAddress() {
	simulatedNowMs = 0U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	VHAL_CHECK(Bind(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));

	simulatedNowMs = 3599999U;
	ServeStep(host, server);
	VHAL_CHECK_EQ(leaseEvents, 1U);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);

	simulatedNowMs = 3600000U;
	ServeStep(host, server);
	VHAL_CHECK_EQ(leaseEvents, 2U);
	VHAL_CHECK(!leaseActive[1]);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);

	simulatedNowMs = 3601000U;
	VHAL_CHECK(OfferedAddress(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));
}


// An offer holds its address for 30 seconds and sends no lease event (RFC 2131 section 4.3.1): a second client gets no answer while the hold lasts,
// and the address is offered to it once the hold has ended.
static void TestOfferHoldsThirtySecondsWithoutEvent() {
	simulatedNowMs = 0U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	SingleServer server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	VHAL_CHECK(OfferedAddress(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK_EQ(leaseEvents, 0U);

	simulatedNowMs = 29999U;
	std::size_t sentHeld = link.SentCount();
	ClientMessage second;
	second.type = typeDiscover;
	second.hardware = macX;
	VHAL_CHECK(InjectClientMessage(link, second));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), sentHeld);

	simulatedNowMs = 30000U;
	VHAL_CHECK(OfferedAddress(link, host, server, macX) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK_EQ(leaseEvents, 0U);
}


// A renewal in RENEWING (REQUEST with ciaddr, unicast) extends the lease from the moment it is acknowledged. The lease ends at the new expiry, not
// at the old one, and it sends an active event for the renewal and an inactive one at its end.
static void TestRenewalExtendsTheLease() {
	simulatedNowMs = 0U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	VHAL_CHECK(Bind(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK(InjectArpReply(link, macA, Ipv4Address(192U, 168U, 1U, 100U)));

	simulatedNowMs = 3000000U;
	VHAL_CHECK(InjectArpReply(link, macA, Ipv4Address(192U, 168U, 1U, 100U)));
	ClientMessage renew;
	renew.type = typeRequest;
	renew.clientAddress = Ipv4Address(192U, 168U, 1U, 100U);
	renew.broadcast = false;
	VHAL_CHECK(InjectClientMessage(link, renew));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	VHAL_CHECK_EQ(leaseEvents, 2U);
	VHAL_CHECK(leaseActive[1]);

	simulatedNowMs = 4000000U;
	ServeStep(host, server);
	VHAL_CHECK_EQ(leaseEvents, 2U);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);

	simulatedNowMs = 6600000U;
	ServeStep(host, server);
	VHAL_CHECK_EQ(leaseEvents, 3U);
	VHAL_CHECK(!leaseActive[2]);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
}


// A lease that runs across the wrap of the interface's clock ends at its own time, not early and not late: the server reads the clock as
// differences, as DhcpClient does (RFC 2131 section 3.3 gives times as relative values).
static void TestLeaseEndsAcrossClockWrap() {
	const uint32 start = 0xFFFFF000U;
	simulatedNowMs = start;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	VHAL_CHECK(Bind(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));

	simulatedNowMs = start + 3599999U;
	ServeStep(host, server);
	VHAL_CHECK_EQ(leaseEvents, 1U);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);

	simulatedNowMs = start + 3600000U;
	ServeStep(host, server);
	VHAL_CHECK_EQ(leaseEvents, 2U);
	VHAL_CHECK(!leaseActive[1]);
}


// An infinite lease (0xFFFFFFFF) is never ended by the clock, and the acknowledgement carries the value in option 51 (RFC 2131 section 3.3).
static void TestInfiniteLeaseNeverExpires() {
	simulatedNowMs = 0xF0000000U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	TcpIp::DhcpServerSettings settings = PoolSettings();
	settings.leaseSeconds = 0xFFFFFFFFU;
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(settings), ResultStatus::ok);

	VHAL_CHECK(Bind(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK_EQ(Uint32OptionOf(ReplyMessageOf(LastSent(link)), TcpIp::DhcpOptionCode::leaseTime), 0xFFFFFFFFU);

	for (uint32 step = 0U; step < 8U; step++) {
		simulatedNowMs = simulatedNowMs + 0x40000000U;
		ServeStep(host, server);
	}

	VHAL_CHECK_EQ(leaseEvents, 1U);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
}


// Sixty days of renewals of one-day leases, from a clock that wraps during the run. A renewal is sent every half day, before the lease ends, so each
// one is acknowledged and the lease stays active. When the renewals stop, the lease ends one day after the last one.
static void TestSixtyDaysOfRenewals() {
	const uint32 dayMs = 86400000U;
	const uint32 renewals = 120U;
	simulatedNowMs = 0xFFFF0000U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	TcpIp::DhcpServerSettings settings = PoolSettings();
	settings.leaseSeconds = 86400U;
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(settings), ResultStatus::ok);

	VHAL_CHECK(Bind(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));
	for (uint32 renewal = 1U; renewal <= renewals; renewal++) {
		simulatedNowMs = simulatedNowMs + dayMs / 2U;
		VHAL_CHECK(InjectArpReply(link, macA, Ipv4Address(192U, 168U, 1U, 100U)));
		ClientMessage renew;
		renew.type = typeRequest;
		renew.clientAddress = Ipv4Address(192U, 168U, 1U, 100U);
		renew.broadcast = false;
		VHAL_CHECK(InjectClientMessage(link, renew));
		ServeStep(host, server);
		VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
		VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
	}

	VHAL_CHECK_EQ(leaseEvents, renewals + 1U);
	simulatedNowMs = simulatedNowMs + dayMs;
	ServeStep(host, server);
	VHAL_CHECK_EQ(leaseEvents, renewals + 2U);
	VHAL_CHECK(!leaseActive[renewals + 1U]);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
}


// A stopped server keeps its bindings: a new start gives the same client its address. A new server object has no bindings, so a client that asks
// for its old address (INIT-REBOOT) gets no answer from it unless it is authoritative, and gets an ACK when it is (RFC 2131 section 4.3.2).
static void TestRestartKeepsBindingsAndAuthorityDecides() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	VHAL_CHECK(Bind(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));

	server.Stop();
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	VHAL_CHECK(OfferedAddress(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));
	server.Stop();

	Server silent(host);
	VHAL_CHECK_EQ(silent.Start(PoolSettings()), ResultStatus::ok);
	ClientMessage reboot;
	reboot.type = typeRequest;
	reboot.hardware = macA;
	reboot.hasRequested = true;
	reboot.requested = Ipv4Address(192U, 168U, 1U, 100U);
	std::size_t sentBefore = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, reboot));
	ServeStep(host, silent);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);
	silent.Stop();

	TcpIp::DhcpServerSettings authoritative = PoolSettings();
	authoritative.authoritative = true;
	Server answering(host);
	VHAL_CHECK_EQ(answering.Start(authoritative), ResultStatus::ok);
	VHAL_CHECK(InjectClientMessage(link, reboot));
	ServeStep(host, answering);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
}


// The counters of Statistics(): each message is counted under the reason it was handled for. A single-address pool shows the no-address and the
// refusal paths; a truncated message is counted as malformed.
static void TestStatisticsCountEachMessage() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	SingleServer server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	VHAL_CHECK(Bind(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));

	ClientMessage late;
	late.type = typeDiscover;
	late.hardware = macX;
	VHAL_CHECK(InjectClientMessage(link, late));
	ServeStep(host, server);

	ClientMessage wrong;
	wrong.type = typeRequest;
	wrong.hasRequested = true;
	wrong.requested = Ipv4Address(192U, 168U, 1U, 101U);
	VHAL_CHECK(InjectClientMessage(link, wrong));
	ServeStep(host, server);

	ClientMessage unknown;
	unknown.type = typeRequest;
	unknown.hardware = macC;
	unknown.hasRequested = true;
	unknown.requested = Ipv4Address(192U, 168U, 1U, 100U);
	VHAL_CHECK(InjectClientMessage(link, unknown));
	ServeStep(host, server);

	std::array<uint8, 255> longIdentifier{};
	std::array<uint8, 255> longExtra{};
	ClientMessage huge;
	huge.type = typeDiscover;
	huge.hardware = macD;
	huge.identifier = longIdentifier;
	huge.extra = longExtra;
	VHAL_CHECK(InjectClientMessage(link, huge));
	ServeStep(host, server);

	TcpIp::DhcpServerStatistics counted = server.GetStatistics();
	VHAL_CHECK_EQ(counted.discoversReceived, 2U);
	VHAL_CHECK_EQ(counted.offersSent, 1U);
	VHAL_CHECK_EQ(counted.requestsReceived, 3U);
	VHAL_CHECK_EQ(counted.acknowledgementsSent, 1U);
	VHAL_CHECK_EQ(counted.negativeAcknowledgementsSent, 1U);
	VHAL_CHECK_EQ(counted.discoversWithoutAddress, 1U);
	VHAL_CHECK_EQ(counted.requestsWithoutAnswer, 1U);
	VHAL_CHECK_EQ(counted.messagesMalformed, 1U);
	VHAL_CHECK_EQ(counted.messagesIgnored, 0U);
}


// The server on an interface without Statistics(): the same answers, with no counters in the object.
static void TestServesWithoutStatistics() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	BareServerInterface host(link);
	VHAL_CHECK_EQ(host.SetAddress(serverAddress, InterfaceTest::netmask24, InterfaceTest::noAddress), ResultStatus::ok);
	BareServer server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	VHAL_CHECK(InjectClientMessage(link, discover));
	host.Poll();
	server.Poll();
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeOffer);
	VHAL_CHECK(ReplyMessageOf(LastSent(link)).yourAddress == Ipv4Address(192U, 168U, 1U, 100U));
}


int main() {
	TestChoiceOrderAndFullPool();
	TestReturningClientGetsItsAddress();
	TestOfferHoldsThirtySecondsWithoutEvent();
	TestRenewalExtendsTheLease();
	TestLeaseEndsAcrossClockWrap();
	TestInfiniteLeaseNeverExpires();
	TestSixtyDaysOfRenewals();
	TestRestartKeepsBindingsAndAuthorityDecides();
	TestStatisticsCountEachMessage();
	TestServesWithoutStatistics();
	return VhalCheck::Finish("TestDhcpServerLeases");
}
