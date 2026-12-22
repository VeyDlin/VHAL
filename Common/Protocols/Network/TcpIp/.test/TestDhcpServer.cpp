#include "DhcpServerTestSupport.h"
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The message rules of the DHCP server on a simulated wire: the pool's checks and the start refusals, the answers to DISCOVER, REQUEST, DECLINE,
// RELEASE and INFORM, the destination of each answer (RFC 2131 section 4.1), the options of each answer (Table 3), the echo of the client identifier
// (RFC 6842 section 3), the keys of the bindings, and the messages that are ignored. Each frame is checked byte for byte through its fields.
using namespace DhcpServerTest;
using namespace InterfaceTest;


// The pool must be host addresses of the server's subnet: not the network address, not the broadcast address, not the server's own address, and
// nothing outside the subnet. Start refuses a lease shorter than 60 seconds too (RFC 2131 section 4.3.1 leaves the lease to local policy).
static void TestPoolMustBeHostAddresses() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);

	TcpIp::DhcpServerSettings settings = PoolSettings();
	settings.firstAddress = Ipv4Address(192U, 168U, 1U, 0U);
	Server network(host);
	VHAL_CHECK_EQ(network.Start(settings), ResultStatus::invalidParameter);

	settings.firstAddress = Ipv4Address(192U, 168U, 1U, 253U);
	Server broadcast(host);
	VHAL_CHECK_EQ(broadcast.Start(settings), ResultStatus::invalidParameter);

	settings.firstAddress = Ipv4Address(192U, 168U, 1U, 1U);
	Server own(host);
	VHAL_CHECK_EQ(own.Start(settings), ResultStatus::invalidParameter);

	settings.firstAddress = Ipv4Address(192U, 168U, 2U, 10U);
	Server outside(host);
	VHAL_CHECK_EQ(outside.Start(settings), ResultStatus::invalidParameter);

	settings = PoolSettings();
	settings.leaseSeconds = 59U;
	Server shortLease(host);
	VHAL_CHECK_EQ(shortLease.Start(settings), ResultStatus::invalidParameter);

	settings = PoolSettings();
	settings.firstAddress = Ipv4Address(192U, 168U, 1U, 250U);
	Server edge(host);
	VHAL_CHECK_EQ(edge.Start(settings), ResultStatus::ok);
	edge.Stop();
}


// Start needs the interface's address, refuses a second start while it runs, and refuses port 67 when another socket holds it.
static void TestStartRefusals() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	Server unaddressed(host);
	VHAL_CHECK_EQ(unaddressed.Start(PoolSettings()), ResultStatus::notReady);

	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::busy);

	Server second(host);
	VHAL_CHECK_EQ(second.Start(PoolSettings()), ResultStatus::addressAlreadyInUse);

	server.Stop();
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
}


// A DISCOVER gets an OFFER to the limited broadcast, from port 67 to port 68, with the address in yiaddr, and the broadcast flag as the client sent it.
// The options are those of Table 3: message type, server identifier, lease time, T1 and T2 (half and seven eighths), and the subnet mask. There is no
// router and no DNS option, since none is set. The message is padded to 300 octets, the BOOTP minimum of RFC 1542 section 2.1; the padding is a
// practical choice of the server, not a rule of RFC 2131.
static void TestDiscoverGetsOffer() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	discover.transaction = 0xCAFEBABEU;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);

	VHAL_CHECK_EQ(AnswersSent(link), 1U);
	std::span<const uint8> frame = LastSent(link);
	VHAL_CHECK_EQ(frame.size(), 42U + 300U);
	VHAL_CHECK(DestinationOf(frame) == broadcastMac);
	VHAL_CHECK(IpDestinationOf(frame) == limitedBroadcast);
	VHAL_CHECK_EQ(UdpSourcePortOf(frame), serverPort);
	VHAL_CHECK_EQ(UdpDestinationPortOf(frame), clientPort);

	TcpIp::DhcpMessage offer = ReplyMessageOf(frame);
	VHAL_CHECK_EQ(offer.operation, TcpIp::DhcpMessage::operationReply);
	VHAL_CHECK_EQ(offer.transactionId, 0xCAFEBABEU);
	VHAL_CHECK(offer.broadcast);
	VHAL_CHECK(offer.yourAddress == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK(offer.clientAddress.IsZero());
	VHAL_CHECK(offer.gatewayAddress.IsZero());
	VHAL_CHECK(offer.clientHardwareAddress == macA);
	VHAL_CHECK(AddressOptionOf(offer, TcpIp::DhcpOptionCode::serverIdentifier) == serverAddress);
	VHAL_CHECK_EQ(Uint32OptionOf(offer, TcpIp::DhcpOptionCode::leaseTime), 3600U);
	VHAL_CHECK_EQ(Uint32OptionOf(offer, TcpIp::DhcpOptionCode::renewalTime), 1800U);
	VHAL_CHECK_EQ(Uint32OptionOf(offer, TcpIp::DhcpOptionCode::rebindingTime), 3150U);
	VHAL_CHECK(AddressOptionOf(offer, TcpIp::DhcpOptionCode::subnetMask) == netmask24);
	VHAL_CHECK(!HasOption(offer, TcpIp::DhcpOptionCode::router));
	VHAL_CHECK(!HasOption(offer, TcpIp::DhcpOptionCode::domainNameServer));
	VHAL_CHECK(!HasOption(offer, TcpIp::DhcpOptionCode::clientIdentifier));
	VHAL_CHECK_EQ(ReplyTypeOf(frame), typeOffer);
}


// A client that clears the broadcast flag gets its OFFER unicast to its hardware address and to yiaddr (RFC 2131 section 4.1), with no ARP.
static void TestOfferToClientWithoutBroadcastFlag() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	discover.broadcast = false;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);

	VHAL_CHECK_EQ(AnswersSent(link), 1U);
	std::span<const uint8> frame = LastSent(link);
	VHAL_CHECK(DestinationOf(frame) == macA);
	VHAL_CHECK(IpDestinationOf(frame) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK_EQ(UdpDestinationPortOf(frame), clientPort);
	VHAL_CHECK(!ReplyMessageOf(frame).broadcast);
}


// The router of option 3 and the DNS servers of option 6 are sent only when they are set. A zero DNS entry is not sent, and with no entry left
// option 6 is not sent at all (RFC 2132 sections 3.5 and 3.8).
static void TestRouterAndDnsOnlyWhenSet() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	TcpIp::DhcpServerSettings settings = PoolSettings();
	settings.router = serverAddress;
	settings.dnsServers[0] = Ipv4Address(192U, 168U, 1U, 53U);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(settings), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	TcpIp::DhcpMessage offer = ReplyMessageOf(LastSent(link));
	VHAL_CHECK(AddressOptionOf(offer, TcpIp::DhcpOptionCode::router) == serverAddress);
	std::span<const uint8> dns;
	VHAL_CHECK(offer.options.Find(TcpIp::DhcpOptionCode::domainNameServer, dns));
	VHAL_CHECK_EQ(dns.size(), 4U);
	VHAL_CHECK(TcpIp::AddressCodec::GetIpv4Address(dns, 0U) == Ipv4Address(192U, 168U, 1U, 53U));

	server.Stop();
	settings.router = Ipv4Address();
	settings.dnsServers[0] = Ipv4Address();
	VHAL_CHECK_EQ(server.Start(settings), ResultStatus::ok);
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	offer = ReplyMessageOf(LastSent(link));
	VHAL_CHECK(!HasOption(offer, TcpIp::DhcpOptionCode::router));
	VHAL_CHECK(!HasOption(offer, TcpIp::DhcpOptionCode::domainNameServer));
}


// The client identifier of the request is sent back unaltered, type byte included, in the OFFER (RFC 6842 section 3).
static void TestClientIdentifierIsEchoed() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	const std::array<uint8, 7> identifier = { 0x01, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
	ClientMessage discover;
	discover.type = typeDiscover;
	discover.identifier = identifier;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);

	std::span<const uint8> echoed;
	VHAL_CHECK(ReplyMessageOf(LastSent(link)).options.Find(TcpIp::DhcpOptionCode::clientIdentifier, echoed));
	VHAL_CHECK_EQ(echoed.size(), identifier.size());
	VHAL_CHECK(std::equal(identifier.begin(), identifier.end(), echoed.begin()));
}


// A REQUEST in SELECTING with this server's identifier and the offered address gets an ACK for that address, with the lease options, and the lease
// starts with a lease event (RFC 2131 section 4.3.2).
static void TestSelectingRequestIsAcknowledged() {
	simulatedNowMs = 0U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	Ipv4Address offered = ReplyMessageOf(LastSent(link)).yourAddress;

	ClientMessage request;
	request.type = typeRequest;
	request.hasRequested = true;
	request.requested = offered;
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);

	VHAL_CHECK_EQ(AnswersSent(link), 2U);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	TcpIp::DhcpMessage ack = ReplyMessageOf(LastSent(link));
	VHAL_CHECK(ack.yourAddress == offered);
	VHAL_CHECK_EQ(Uint32OptionOf(ack, TcpIp::DhcpOptionCode::leaseTime), 3600U);
	VHAL_CHECK_EQ(leaseEvents, 1U);
	VHAL_CHECK(leaseActive[0]);
	VHAL_CHECK(leaseAddress[0] == offered);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
}


// A REQUEST that names another server is not answered, and it frees this server's offer, so the address is offered again to the next client. The
// pool has one address, so the next client can only get the freed one.
static void TestRequestForAnotherServerIsSilentAndFreesOffer() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	SingleServer server(host);
	TcpIp::DhcpServerSettings settings = PoolSettings();
	VHAL_CHECK_EQ(server.Start(settings), ResultStatus::ok);

	Ipv4Address offered = OfferedAddress(link, host, server, macA);
	std::size_t sentAfterOffer = link.SentCount();

	ClientMessage request;
	request.type = typeRequest;
	request.hasRequested = true;
	request.requested = offered;
	request.hasServer = true;
	request.server = Ipv4Address(192U, 168U, 1U, 9U);
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), sentAfterOffer);

	VHAL_CHECK(OfferedAddress(link, host, server, macX) == offered);
}


// A REQUEST in SELECTING for an address that was not offered is refused with a NAK. The NAK is broadcast, carries the server identifier and the
// client identifier, and has no lease time, no subnet mask and no other option (Table 3).
static void TestRequestWithoutOfferIsNaked() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	const std::array<uint8, 3> identifier = { 0x01, 0x0A, 0x0B };
	ClientMessage request;
	request.type = typeRequest;
	request.hasRequested = true;
	request.requested = Ipv4Address(192U, 168U, 1U, 101U);
	request.hasServer = true;
	request.server = serverAddress;
	request.identifier = identifier;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);

	VHAL_CHECK_EQ(AnswersSent(link), 1U);
	std::span<const uint8> frame = LastSent(link);
	VHAL_CHECK_EQ(ReplyTypeOf(frame), typeNegativeAcknowledge);
	VHAL_CHECK(DestinationOf(frame) == broadcastMac);
	VHAL_CHECK(IpDestinationOf(frame) == limitedBroadcast);
	TcpIp::DhcpMessage nak = ReplyMessageOf(frame);
	VHAL_CHECK(nak.yourAddress.IsZero());
	VHAL_CHECK(AddressOptionOf(nak, TcpIp::DhcpOptionCode::serverIdentifier) == serverAddress);
	VHAL_CHECK(!HasOption(nak, TcpIp::DhcpOptionCode::leaseTime));
	VHAL_CHECK(!HasOption(nak, TcpIp::DhcpOptionCode::subnetMask));
	VHAL_CHECK(HasOption(nak, TcpIp::DhcpOptionCode::clientIdentifier));
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
}


// A REQUEST in INIT-REBOOT (option 50, no server identifier, ciaddr zero) from a client that has no binding is not answered when the server is not
// authoritative: RFC 2131 section 4.3.2 requires silence, so the other servers on the wire can answer.
static void TestUnknownClientIsSilentWithoutAuthority() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage reboot;
	reboot.type = typeRequest;
	reboot.hasRequested = true;
	reboot.requested = Ipv4Address(192U, 168U, 1U, 100U);
	VHAL_CHECK(InjectClientMessage(link, reboot));
	ServeStep(host, server);
	VHAL_CHECK_EQ(AnswersSent(link), 0U);
}


// An authoritative server answers an INIT-REBOOT request from an unknown client: ACK when the address is free, and NAK when another client holds it.
static void TestAuthoritativeAcknowledgesFreeAddressAndNaksTakenOne() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	TcpIp::DhcpServerSettings settings = PoolSettings();
	settings.authoritative = true;
	Server server(host);
	VHAL_CHECK_EQ(server.Start(settings), ResultStatus::ok);

	ClientMessage reboot;
	reboot.type = typeRequest;
	reboot.hasRequested = true;
	reboot.requested = Ipv4Address(192U, 168U, 1U, 100U);
	VHAL_CHECK(InjectClientMessage(link, reboot));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	VHAL_CHECK(ReplyMessageOf(LastSent(link)).yourAddress == Ipv4Address(192U, 168U, 1U, 100U));

	ClientMessage other = reboot;
	other.hardware = macX;
	VHAL_CHECK(InjectClientMessage(link, other));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeNegativeAcknowledge);
}


// A client with a binding whose REQUEST names another address gets a NAK, since the binding and the address do not agree. A REQUEST for an address
// outside the subnet gets a NAK from any server, even one that is silent for unknown clients (RFC 2131 section 4.3.2).
static void TestWrongOrOffSubnetRequestIsNaked() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	ClientMessage request;
	request.type = typeRequest;
	request.hasRequested = true;
	request.requested = Ipv4Address(192U, 168U, 1U, 100U);
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);

	ClientMessage wrong;
	wrong.type = typeRequest;
	wrong.hasRequested = true;
	wrong.requested = Ipv4Address(192U, 168U, 1U, 101U);
	VHAL_CHECK(InjectClientMessage(link, wrong));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeNegativeAcknowledge);

	ClientMessage offSubnet;
	offSubnet.type = typeRequest;
	offSubnet.hardware = macX;
	offSubnet.hasRequested = true;
	offSubnet.requested = Ipv4Address(10U, 0U, 0U, 5U);
	VHAL_CHECK(InjectClientMessage(link, offSubnet));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeNegativeAcknowledge);
}


// A renewal's ACK goes unicast to ciaddr (RFC 2131 section 4.1). The server learns the client's MAC from its ARP reply first, since the ACK waits
// for ARP otherwise. The renewal keeps the same address.
static void TestRenewalIsAcknowledgedToClientAddress() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	ClientMessage request;
	request.type = typeRequest;
	request.hasRequested = true;
	request.requested = Ipv4Address(192U, 168U, 1U, 100U);
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);

	VHAL_CHECK(InjectArpReply(link, macA, Ipv4Address(192U, 168U, 1U, 100U)));
	simulatedNowMs = 1000U;
	ClientMessage renew;
	renew.type = typeRequest;
	renew.clientAddress = Ipv4Address(192U, 168U, 1U, 100U);
	renew.broadcast = false;
	std::size_t before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, renew));
	ServeStep(host, server);

	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::span<const uint8> frame = LastSent(link);
	VHAL_CHECK_EQ(ReplyTypeOf(frame), typeAcknowledge);
	VHAL_CHECK(IpDestinationOf(frame) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK(DestinationOf(frame) == macA);
	VHAL_CHECK(ReplyMessageOf(frame).clientAddress == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK(ReplyMessageOf(frame).yourAddress == Ipv4Address(192U, 168U, 1U, 100U));
}


// An INFORM is answered with an ACK unicast to ciaddr, with no yiaddr, no lease time, no renewal time and no rebinding time, and with the
// subnet mask (RFC 2131 section 4.3.5).
static void TestInformAcknowledgesWithoutLease() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	VHAL_CHECK(InjectArpReply(link, macX, Ipv4Address(192U, 168U, 1U, 77U)));
	ClientMessage inform;
	inform.type = typeInform;
	inform.hardware = macX;
	inform.clientAddress = Ipv4Address(192U, 168U, 1U, 77U);
	inform.broadcast = false;
	std::size_t before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, inform));
	ServeStep(host, server);

	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::span<const uint8> frame = LastSent(link);
	VHAL_CHECK_EQ(ReplyTypeOf(frame), typeAcknowledge);
	VHAL_CHECK(IpDestinationOf(frame) == Ipv4Address(192U, 168U, 1U, 77U));
	VHAL_CHECK_EQ(UdpDestinationPortOf(frame), clientPort);
	TcpIp::DhcpMessage ack = ReplyMessageOf(frame);
	VHAL_CHECK(ack.yourAddress.IsZero());
	VHAL_CHECK(!HasOption(ack, TcpIp::DhcpOptionCode::leaseTime));
	VHAL_CHECK(!HasOption(ack, TcpIp::DhcpOptionCode::renewalTime));
	VHAL_CHECK(!HasOption(ack, TcpIp::DhcpOptionCode::rebindingTime));
	VHAL_CHECK(AddressOptionOf(ack, TcpIp::DhcpOptionCode::subnetMask) == netmask24);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
}


// A DECLINE with this server's identifier takes the address out of use for 600 seconds (RFC 2131 section 4.3.3). The other three addresses are
// leased, so the declined one is the only free address: no client gets an answer until the hold has ended, and then the first DISCOVER gets it.
// A DECLINE that names another server is ignored.
static void TestDeclineHoldsAddressSixHundredSeconds() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	Ipv4Address declined = OfferedAddress(link, host, server, macA);
	VHAL_CHECK(declined == Ipv4Address(192U, 168U, 1U, 100U));

	ClientMessage decline;
	decline.type = typeDecline;
	decline.hardware = macA;
	decline.hasRequested = true;
	decline.requested = declined;
	decline.hasServer = true;
	decline.server = Ipv4Address(192U, 168U, 1U, 9U);
	std::size_t sentBefore = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, decline));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);

	decline.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, decline));
	ServeStep(host, server);

	VHAL_CHECK(Bind(link, host, server, macX) == Ipv4Address(192U, 168U, 1U, 101U));
	VHAL_CHECK(Bind(link, host, server, macC) == Ipv4Address(192U, 168U, 1U, 102U));
	VHAL_CHECK(Bind(link, host, server, macD) == Ipv4Address(192U, 168U, 1U, 103U));

	simulatedNowMs = 599999U;
	std::size_t sentWhileHeld = link.SentCount();
	ClientMessage late;
	late.type = typeDiscover;
	late.hardware = macE;
	VHAL_CHECK(InjectClientMessage(link, late));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), sentWhileHeld);

	simulatedNowMs = 600000U;
	VHAL_CHECK(OfferedAddress(link, host, server, macE) == declined);
}


// A RELEASE with this server's identifier and the bound address ends the lease, with a lease event that is not active. The binding stays, so the
// same client gets the same address back (RFC 2131 section 4.3.1 and 4.3.4).
static void TestReleaseEndsLeaseAndKeepsBinding() {
	simulatedNowMs = 0U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	Ipv4Address bound = ReplyMessageOf(LastSent(link)).yourAddress;
	ClientMessage request = discover;
	request.type = typeRequest;
	request.hasRequested = true;
	request.requested = bound;
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);

	ClientMessage release;
	release.type = typeRelease;
	release.clientAddress = bound;
	release.broadcast = false;
	release.hasServer = true;
	release.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, release));
	ServeStep(host, server);
	VHAL_CHECK_EQ(leaseEvents, 2U);
	VHAL_CHECK(!leaseActive[1]);
	VHAL_CHECK(leaseAddress[1] == bound);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
	VHAL_CHECK(OfferedAddress(link, host, server, macA) == bound);
}


// Messages that are not handled: a message with a relay address (giaddr), a BOOTREPLY, a message with an unknown type, a message without option 53,
// and a truncated message. None of them is answered, and each one is counted as ignored or malformed.
static void TestRelayAndMalformedMessagesAreIgnored() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	std::array<uint8, 300> message{};
	std::size_t length = EncodeClientMessage(message, discover);
	VHAL_CHECK(length > 0U);

	// The control: the message as it is gets an OFFER, so the answers below are counted from here.
	InjectRawBroadcast(link, std::span<const uint8>(message.data(), length));
	ServeStep(host, server);
	VHAL_CHECK_EQ(AnswersSent(link), 1U);
	std::size_t answered = link.SentCount();

	std::array<uint8, 300> relayed = message;
	relayed[24] = 192U;
	relayed[25] = 168U;
	relayed[26] = 1U;
	relayed[27] = 5U;
	InjectRawBroadcast(link, std::span<const uint8>(relayed.data(), length));
	ServeStep(host, server);

	std::array<uint8, 300> reply = message;
	reply[0] = TcpIp::DhcpMessage::operationReply;
	InjectRawBroadcast(link, std::span<const uint8>(reply.data(), length));
	ServeStep(host, server);

	ClientMessage unknown = discover;
	unknown.type = 0x7FU;
	std::array<uint8, 300> unknownMessage{};
	std::size_t unknownLength = EncodeClientMessage(unknownMessage, unknown);
	InjectRawBroadcast(link, std::span<const uint8>(unknownMessage.data(), unknownLength));
	ServeStep(host, server);

	std::array<uint8, 300> untyped = message;
	untyped[240] = 0U;
	untyped[241] = 0U;
	untyped[242] = 0U;
	InjectRawBroadcast(link, std::span<const uint8>(untyped.data(), length));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), answered);

	std::array<uint8, 255> longIdentifier{};
	std::array<uint8, 255> longExtra{};
	ClientMessage huge = discover;
	huge.identifier = longIdentifier;
	huge.extra = longExtra;
	std::array<uint8, 1200> hugeMessage{};
	std::size_t hugeLength = EncodeClientMessage(hugeMessage, huge);
	VHAL_CHECK(hugeLength > 576U);
	VHAL_CHECK(InjectClientMessage(link, huge));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), answered);
	VHAL_CHECK_EQ(server.GetStatistics().messagesMalformed, 1U);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
}


// The keys of the bindings: a client identifier of 2 to 24 bytes is the key, so a client with one identifier keeps its address; a client whose
// identifier is longer than 24 bytes is keyed by its hardware address; and an identifier never equals a hardware address, even when the bytes match.
static void TestIdentifierKeysAndFallback() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	VHAL_CHECK(OfferedAddress(link, host, server, macX) == Ipv4Address(192U, 168U, 1U, 100U));

	const std::array<uint8, 6> bytesOfMacX = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x32 };
	ClientMessage byIdentifier;
	byIdentifier.type = typeDiscover;
	byIdentifier.hardware = macA;
	byIdentifier.identifier = bytesOfMacX;
	VHAL_CHECK(InjectClientMessage(link, byIdentifier));
	ServeStep(host, server);
	VHAL_CHECK(ReplyMessageOf(LastSent(link)).yourAddress == Ipv4Address(192U, 168U, 1U, 101U));

	const std::array<uint8, 25> longIdentifier = { 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42,
		0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42 };
	ClientMessage fallback;
	fallback.type = typeDiscover;
	fallback.hardware = macC;
	fallback.identifier = longIdentifier;
	VHAL_CHECK(InjectClientMessage(link, fallback));
	ServeStep(host, server);
	Ipv4Address first = ReplyMessageOf(LastSent(link)).yourAddress;
	VHAL_CHECK(first == Ipv4Address(192U, 168U, 1U, 102U));
	VHAL_CHECK(OfferedAddress(link, host, server, macC) == first);
}


// Sends a REQUEST in SELECTING for an address that was offered to mac, serves it, and returns the address of the reply, which the caller checks is an ACK.
static Ipv4Address RequestOffered(SimulatedLink& link, ServerInterface& host, Server& server, MacAddress mac, Ipv4Address offered) {
	ClientMessage request;
	request.type = typeRequest;
	request.hardware = mac;
	request.hasRequested = true;
	request.requested = offered;
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	return ReplyMessageOf(LastSent(link)).yourAddress;
}


// A client that declines its address and asks again gets another one at once: the decline unbinds its slot, so the declined address is not offered
// to it, and its new binding is the next free address (RFC 2131 section 4.3.3). After the hold it still has one slot, and the declined address is free
// for another client (RFC 2131 section 4.3.1).
static void TestDeclinedClientGetsAnotherAddress() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	Ipv4Address declined = Bind(link, host, server, macA);
	VHAL_CHECK(declined == Ipv4Address(192U, 168U, 1U, 100U));

	ClientMessage decline;
	decline.type = typeDecline;
	decline.hardware = macA;
	decline.hasRequested = true;
	decline.requested = declined;
	decline.hasServer = true;
	decline.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, decline));
	ServeStep(host, server);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);

	Ipv4Address again = OfferedAddress(link, host, server, macA);
	VHAL_CHECK(again == Ipv4Address(192U, 168U, 1U, 101U));
	VHAL_CHECK(RequestOffered(link, host, server, macA, again) == again);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);

	simulatedNowMs = 600000U;
	VHAL_CHECK(OfferedAddress(link, host, server, macA) == again);
	VHAL_CHECK(Bind(link, host, server, macC) == Ipv4Address(192U, 168U, 1U, 102U));
	VHAL_CHECK(Bind(link, host, server, macD) == Ipv4Address(192U, 168U, 1U, 103U));
	VHAL_CHECK(OfferedAddress(link, host, server, macE) == declined);
	VHAL_CHECK_EQ(server.ActiveLeases(), 3U);
}


// A DECLINE from a client that does not hold the address is ignored: the lease stays, and no lease event is given.
static void TestDeclineOfAnotherClientIsIgnored() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	server.SetLeaseHandler(&RecordLease);
	ResetLeases();

	Ipv4Address leased = Bind(link, host, server, macA);
	VHAL_CHECK_EQ(leaseEvents, 1U);

	ClientMessage decline;
	decline.type = typeDecline;
	decline.hardware = macE;
	decline.hasRequested = true;
	decline.requested = leased;
	decline.hasServer = true;
	decline.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, decline));
	ServeStep(host, server);

	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
	VHAL_CHECK_EQ(leaseEvents, 1U);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 1U);
	VHAL_CHECK(RequestOffered(link, host, server, macA, leased) == leased);
}


// A REQUEST in SELECTING that repeats an acknowledged one, from the client that holds the lease, gets the same ACK (RFC 2131 section 4.3.2): a client
// whose ACK was lost repeats its REQUEST.
static void TestRepeatedRequestGetsAnAck() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	Ipv4Address leased = Bind(link, host, server, macA);
	VHAL_CHECK(RequestOffered(link, host, server, macA, leased) == leased);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
}


// The ACK that the server could not send leaves the offer in place: the lease is not bound, and the client's next REQUEST, once the link is up
// again, is acknowledged. The link is down while the REQUEST is served, so the ACK's send fails.
static void TestAckThatFailsToSendKeepsTheOffer() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	Ipv4Address offered = OfferedAddress(link, host, server, macA);
	link.SetUp(false);
	ClientMessage request;
	request.type = typeRequest;
	request.hardware = macA;
	request.hasRequested = true;
	request.requested = offered;
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
	VHAL_CHECK_EQ(server.GetStatistics().acknowledgementsSent, 0U);

	link.SetUp(true);
	VHAL_CHECK(RequestOffered(link, host, server, macA, offered) == offered);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
}


// A DISCOVER from a client that holds a lease gets an OFFER of the same address, and its REQUEST is acknowledged with it (RFC 2131 section 4.3.1).
static void TestDiscoverDuringALease() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	Ipv4Address leased = Bind(link, host, server, macA);
	VHAL_CHECK(OfferedAddress(link, host, server, macA) == leased);
	VHAL_CHECK(RequestOffered(link, host, server, macA, leased) == leased);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
}


// A REQUEST in SELECTING, with this server's identifier, that comes after the offer has ended is acknowledged: the slot is still bound to the client and
// nobody else has it, so the binding stays after the hold (RFC 2131 section 4.3.2). A slow client gets its address this way.
static void TestRequestAfterTheOfferEnded() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	Ipv4Address offered = OfferedAddress(link, host, server, macA);
	simulatedNowMs = 30000U;
	ServeStep(host, server);

	ClientMessage request;
	request.type = typeRequest;
	request.hardware = macA;
	request.hasRequested = true;
	request.requested = offered;
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	VHAL_CHECK(ReplyMessageOf(LastSent(link)).yourAddress == offered);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
}


// A REQUEST with no server identifier (INIT-REBOOT), for an address that was offered and whose offer has ended, is acknowledged: the binding stays after
// the hold (RFC 2131 section 4.3.2).
static void TestRequestWithoutServerIdentifierAfterTheOfferEnded() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	Ipv4Address offered = OfferedAddress(link, host, server, macA);
	simulatedNowMs = 30000U;
	ServeStep(host, server);

	ClientMessage request;
	request.type = typeRequest;
	request.hardware = macA;
	request.hasRequested = true;
	request.requested = offered;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	VHAL_CHECK(ReplyMessageOf(LastSent(link)).yourAddress == offered);
}


// A REQUEST in SELECTING, with this server's identifier, that comes after the offer has ended is refused when another client has taken the slot in the
// meantime. The pool has one address, so the other client's DISCOVER gets the address that the ended offer held. The slot is bound to that client, so the
// first client's REQUEST is refused with a NAK, and the first client has no lease.
static void TestRequestAfterTheSlotWasTaken() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	SingleServer server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	Ipv4Address offered = OfferedAddress(link, host, server, macA);
	simulatedNowMs = 30000U;
	ServeStep(host, server);
	VHAL_CHECK(OfferedAddress(link, host, server, macX) == offered);

	ClientMessage request;
	request.type = typeRequest;
	request.hardware = macA;
	request.hasRequested = true;
	request.requested = offered;
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeNegativeAcknowledge);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
}


// A message whose hardware type is not Ethernet, or whose hardware length is not 6, is ignored: no answer, and it is counted as ignored. The same
// message as it is gets an OFFER, as the control.
static void TestNonEthernetMessagesAreIgnored() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage discover;
	discover.type = typeDiscover;
	std::array<uint8, 300> message{};
	std::size_t length = EncodeClientMessage(message, discover);
	VHAL_CHECK(length > 0U);

	InjectRawBroadcast(link, std::span<const uint8>(message.data(), length));
	ServeStep(host, server);
	VHAL_CHECK_EQ(AnswersSent(link), 1U);
	std::size_t answered = link.SentCount();

	std::array<uint8, 300> hardwareType = message;
	hardwareType[1] = 6U;
	InjectRawBroadcast(link, std::span<const uint8>(hardwareType.data(), length));
	ServeStep(host, server);

	std::array<uint8, 300> noLength = message;
	noLength[2] = 0U;
	InjectRawBroadcast(link, std::span<const uint8>(noLength.data(), length));
	ServeStep(host, server);

	std::array<uint8, 300> longLength = message;
	longLength[2] = 16U;
	InjectRawBroadcast(link, std::span<const uint8>(longLength.data(), length));
	ServeStep(host, server);

	VHAL_CHECK_EQ(link.SentCount(), answered);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 3U);
}


// A REQUEST whose server identifier option is not four bytes is malformed, and it gets no answer, even though it names an address that the client
// may hold. The identifier is an IP address (RFC 2132 section 9.7).
static void TestRequestWithShortServerIdentifierIsMalformed() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	std::array<uint8, 300> message{};
	TcpIp::DhcpMessage header;
	header.operation = TcpIp::DhcpMessage::operationRequest;
	header.broadcast = true;
	header.clientHardwareAddress = macA;
	VHAL_CHECK(header.EncodeHeader(message).IsOk());
	TcpIp::DhcpOptionWriter writer(message, TcpIp::DhcpMessage::optionsOffset);
	writer.AddByte(TcpIp::DhcpOptionCode::messageType, typeRequest);
	writer.AddAddress(TcpIp::DhcpOptionCode::requestedAddress, Ipv4Address(192U, 168U, 1U, 100U));
	const std::array<uint8, 3> shortIdentifier = { 192U, 168U, 1U };
	writer.Add(TcpIp::DhcpOptionCode::serverIdentifier, shortIdentifier);
	Result<std::size_t> length = writer.Finish();
	VHAL_CHECK(length.IsOk());

	InjectRawBroadcast(link, std::span<const uint8>(message.data(), length.Value()));
	ServeStep(host, server);
	VHAL_CHECK_EQ(AnswersSent(link), 0U);
	VHAL_CHECK_EQ(server.GetStatistics().messagesMalformed, 1U);
	VHAL_CHECK_EQ(server.GetStatistics().requestsReceived, 0U);
}


// An INFORM whose ciaddr is off the server's subnet has no address to answer on this link, so it is ignored.
static void TestInformOffSubnetIsIgnored() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage inform;
	inform.type = typeInform;
	inform.hardware = macA;
	inform.clientAddress = Ipv4Address(10U, 0U, 0U, 5U);
	VHAL_CHECK(InjectClientMessage(link, inform));
	ServeStep(host, server);
	VHAL_CHECK_EQ(AnswersSent(link), 0U);
	VHAL_CHECK_EQ(server.GetStatistics().informsReceived, 1U);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 1U);
}


// A change of the interface's address to another subnet makes the pool invalid: the lease ends with an inactive event, and nothing is offered. When the
// address is set back, the pool is valid again and the server offers from it again.
static void TestAddressChangeStopsServing() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	server.SetLeaseHandler(&RecordLease);
	ResetLeases();

	Ipv4Address leased = Bind(link, host, server, macA);
	VHAL_CHECK_EQ(leaseEvents, 1U);
	VHAL_CHECK(leaseActive[0]);

	VHAL_CHECK_EQ(host.SetAddress(Ipv4Address(192U, 168U, 2U, 1U), netmask24, noAddress), ResultStatus::ok);
	ServeStep(host, server);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
	VHAL_CHECK_EQ(leaseEvents, 2U);
	VHAL_CHECK(!leaseActive[1]);
	VHAL_CHECK(leaseAddress[1] == leased);

	std::size_t sentBefore = link.SentCount();
	ClientMessage discover;
	discover.type = typeDiscover;
	discover.hardware = macC;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);

	VHAL_CHECK_EQ(host.SetAddress(serverAddress, netmask24, noAddress), ResultStatus::ok);
	ServeStep(host, server);
	VHAL_CHECK(OfferedAddress(link, host, server, macC) == Ipv4Address(192U, 168U, 1U, 100U));
}


// Sends a DISCOVER as the message is given, serves it, and returns the address of the OFFER that the server sent.
template <typename ServerType>
static Ipv4Address OfferTo(SimulatedLink& link, ServerInterface& host, ServerType& server, const ClientMessage& discover) {
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeOffer);
	return ReplyMessageOf(LastSent(link)).yourAddress;
}


// Two clients with different hardware addresses and 25-byte identifiers that are equal in their first 24 bytes get two addresses: an identifier of more
// than 24 bytes is not a key, so the hardware address is (RFC 2131 section 4.2). A client keeps its address when its identifier is sent again.
static void TestLongIdentifiersFallBackToHardwareAddress() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	const std::array<uint8, 25> identifierOfA = { 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42,
		0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x01 };
	const std::array<uint8, 25> identifierOfX = { 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42,
		0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x02 };

	ClientMessage first;
	first.type = typeDiscover;
	first.hardware = macA;
	first.identifier = identifierOfA;
	VHAL_CHECK(OfferTo(link, host, server, first) == Ipv4Address(192U, 168U, 1U, 100U));

	ClientMessage second;
	second.type = typeDiscover;
	second.hardware = macX;
	second.identifier = identifierOfX;
	VHAL_CHECK(OfferTo(link, host, server, second) == Ipv4Address(192U, 168U, 1U, 101U));

	VHAL_CHECK(OfferTo(link, host, server, first) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK(OfferTo(link, host, server, second) == Ipv4Address(192U, 168U, 1U, 101U));
}


// An identifier of exactly 24 bytes is the key: the same identifier from a client with another hardware address gets the same address.
static void TestIdentifierOfTwentyFourBytesIsTheKey() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	const std::array<uint8, 24> identifier = { 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42,
		0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42, 0x42 };

	ClientMessage first;
	first.type = typeDiscover;
	first.hardware = macA;
	first.identifier = identifier;
	VHAL_CHECK(OfferTo(link, host, server, first) == Ipv4Address(192U, 168U, 1U, 100U));

	ClientMessage other;
	other.type = typeDiscover;
	other.hardware = macX;
	other.identifier = identifier;
	VHAL_CHECK(OfferTo(link, host, server, other) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK(OfferTo(link, host, server, first) == Ipv4Address(192U, 168U, 1U, 100U));
}


// Identifiers of 1 byte and of 0 bytes are not keys (RFC 2131 section 4.2): the clients are keyed by their hardware addresses, so two clients with the
// same identifier of 1 byte get two addresses, and a client with an empty identifier gets the address of its hardware address.
static void TestShortIdentifiersFallBackToHardwareAddress() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	const std::array<uint8, 1> identifier = { 0x01 };

	ClientMessage first;
	first.type = typeDiscover;
	first.hardware = macA;
	first.identifier = identifier;
	VHAL_CHECK(OfferTo(link, host, server, first) == Ipv4Address(192U, 168U, 1U, 100U));

	ClientMessage second = first;
	second.hardware = macX;
	VHAL_CHECK(OfferTo(link, host, server, second) == Ipv4Address(192U, 168U, 1U, 101U));
	VHAL_CHECK(OfferTo(link, host, server, first) == Ipv4Address(192U, 168U, 1U, 100U));

	ClientMessage empty;
	empty.type = typeDiscover;
	empty.hardware = macE;
	empty.emptyIdentifier = true;
	VHAL_CHECK(OfferTo(link, host, server, empty) == Ipv4Address(192U, 168U, 1U, 102U));

	ClientMessage emptyAgain = empty;
	emptyAgain.hardware = macA;
	VHAL_CHECK(OfferTo(link, host, server, emptyAgain) == Ipv4Address(192U, 168U, 1U, 100U));
}


// The source of a message is 0.0.0.0 or an address of the subnet. A DISCOVER from a host behind the gateway is not served: no OFFER goes out, and the
// message is counted as ignored. The same DISCOVER from an address of the subnet is served.
static void TestSourceMustBeUnspecifiedOrOnSubnet() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage routed;
	routed.type = typeDiscover;
	routed.hardware = macA;
	routed.hasSource = true;
	routed.source = Ipv4Address(10U, 0U, 0U, 5U);
	routed.hasFrameMac = true;
	routed.frameMac = gatewayMac;
	std::size_t before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, routed));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 1U);

	// The control: the same message from an address of the subnet is served.
	routed.source = Ipv4Address(192U, 168U, 1U, 50U);
	routed.hasFrameMac = false;
	VHAL_CHECK(InjectClientMessage(link, routed));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeOffer);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 1U);
}


// The hardware address of a message is one station's unicast address: not zero, and without the group bit. A DISCOVER whose hardware address is the
// broadcast, a multicast or the zero address is not served, and each is counted as ignored. The same DISCOVER with a unicast hardware address is served.
static void TestChaddrMustBeUnicast() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	const MacAddress multicast{ { 0x01, 0x00, 0x5E, 0x00, 0x00, 0x01 } };
	const MacAddress zero{};
	const MacAddress hardwareAddresses[3] = { broadcastMac, multicast, zero };
	std::size_t before = link.SentCount();
	for (const MacAddress& hardware : hardwareAddresses) {
		ClientMessage discover;
		discover.type = typeDiscover;
		discover.hardware = hardware;
		discover.hasFrameMac = true;
		discover.frameMac = macA;
		VHAL_CHECK(InjectClientMessage(link, discover));
		ServeStep(host, server);
	}

	VHAL_CHECK_EQ(link.SentCount(), before);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 3U);

	// The control: the same DISCOVER with a unicast hardware address is served.
	VHAL_CHECK(OfferedAddress(link, host, server, macA) == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 3U);
}


// ciaddr is zero in a DISCOVER, a DECLINE, a REQUEST with a server identifier (SELECTING) and a REQUEST with option 50 (INIT-REBOOT) (RFC 2131 section
// 4.3.2 and Table 5). Each of these with a ciaddr is not served, and counted as ignored; the same message with ciaddr zero is served. The source of
// each is its ciaddr, so only this rule is broken.
static void TestCiaddrIsZeroInDiscoverDeclineAndRequests() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	const Ipv4Address first(192U, 168U, 1U, 100U);

	ClientMessage discover;
	discover.type = typeDiscover;
	discover.hardware = macA;
	discover.clientAddress = first;
	std::size_t before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before);
	discover.clientAddress = Ipv4Address();
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeOffer);
	VHAL_CHECK(ReplyMessageOf(LastSent(link)).yourAddress == first);

	ClientMessage selecting;
	selecting.type = typeRequest;
	selecting.hardware = macA;
	selecting.clientAddress = first;
	selecting.hasRequested = true;
	selecting.requested = first;
	selecting.hasServer = true;
	selecting.server = serverAddress;
	before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, selecting));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before);
	selecting.clientAddress = Ipv4Address();
	VHAL_CHECK(InjectClientMessage(link, selecting));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);

	// The DECLINE with a ciaddr is not served, so the lease stays; the same DECLINE with ciaddr zero ends it, as the decline rule says.
	ClientMessage decline;
	decline.type = typeDecline;
	decline.hardware = macA;
	decline.clientAddress = first;
	decline.hasRequested = true;
	decline.requested = first;
	decline.hasServer = true;
	decline.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, decline));
	ServeStep(host, server);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
	decline.clientAddress = Ipv4Address();
	VHAL_CHECK(InjectClientMessage(link, decline));
	ServeStep(host, server);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);

	// INIT-REBOOT: a client with a binding asks for its address with option 50, with ciaddr zero (RFC 2131 section 4.4.2).
	const Ipv4Address second = Bind(link, host, server, macC);
	ClientMessage reboot;
	reboot.type = typeRequest;
	reboot.hardware = macC;
	reboot.clientAddress = second;
	reboot.hasRequested = true;
	reboot.requested = second;
	before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, reboot));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before);
	reboot.clientAddress = Ipv4Address();
	VHAL_CHECK(InjectClientMessage(link, reboot));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 4U);
}


// The source of a RENEWING or REBINDING REQUEST is 0.0.0.0 or its ciaddr, and the source of a RELEASE and of an INFORM is its ciaddr (RFC 2131 section
// 4.3.4 and 4.3.5, and the rule of section 4.3.2 that the server trusts ciaddr). A message from another address of the subnet is not served, and is
// counted as ignored. The same messages from their ciaddr, or a renewal from 0.0.0.0, are served.
static void TestSourceOfCiaddrMessagesIsTheirAddress() {
	simulatedNowMs = 0U;
	ResetLeases();
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	const Ipv4Address bound(192U, 168U, 1U, 100U);
	VHAL_CHECK(Bind(link, host, server, macA) == bound);

	ClientMessage renew;
	renew.type = typeRequest;
	renew.hardware = macA;
	renew.clientAddress = bound;
	renew.broadcast = false;
	renew.hasSource = true;
	renew.source = Ipv4Address(192U, 168U, 1U, 50U);
	std::size_t before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, renew));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before);

	// The controls: the renewal from its ciaddr, and from 0.0.0.0 (RFC 2131 section 4.3.2, RENEWING and REBINDING).
	renew.source = bound;
	VHAL_CHECK(InjectClientMessage(link, renew));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	renew.source = Ipv4Address();
	renew.broadcast = true;
	VHAL_CHECK(InjectClientMessage(link, renew));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 1U);

	// A RELEASE from 0.0.0.0, and from another address of the subnet, does not end the lease.
	ClientMessage release;
	release.type = typeRelease;
	release.hardware = macA;
	release.clientAddress = bound;
	release.hasServer = true;
	release.server = serverAddress;
	release.broadcast = false;
	release.hasSource = true;
	release.source = Ipv4Address(192U, 168U, 1U, 50U);
	std::size_t events = leaseEvents;
	VHAL_CHECK(InjectClientMessage(link, release));
	ServeStep(host, server);
	release.source = Ipv4Address();
	VHAL_CHECK(InjectClientMessage(link, release));
	ServeStep(host, server);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
	VHAL_CHECK_EQ(leaseEvents, events);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 3U);

	// The control: the RELEASE from its ciaddr ends the lease, with an event that is not active.
	release.source = bound;
	VHAL_CHECK(InjectClientMessage(link, release));
	ServeStep(host, server);
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
	VHAL_CHECK_EQ(leaseEvents, events + 1U);
	VHAL_CHECK(!leaseActive[events]);
	VHAL_CHECK(leaseAddress[events] == bound);

	// An INFORM from another address of the subnet is not answered. The control: from its ciaddr it is acknowledged.
	const Ipv4Address client(192U, 168U, 1U, 77U);
	ClientMessage inform;
	inform.type = typeInform;
	inform.hardware = macX;
	inform.clientAddress = client;
	inform.broadcast = false;
	inform.hasSource = true;
	inform.source = Ipv4Address(192U, 168U, 1U, 50U);
	before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, inform));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before);
	inform.source = client;
	before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, inform));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	VHAL_CHECK(IpDestinationOf(LastSent(link)) == client);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 4U);
}


// An INFORM is answered only when its ciaddr is a host address of the subnet: the network address of the subnet is not one, so that message is not
// served and is counted as ignored. The control: an INFORM from a host address of the subnet is served.
static void TestInformAddressMustBeAHostAddress() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	ClientMessage inform;
	inform.type = typeInform;
	inform.hardware = macX;
	inform.clientAddress = Ipv4Address(192U, 168U, 1U, 0U);
	inform.broadcast = false;
	inform.hasSource = true;
	inform.source = Ipv4Address(192U, 168U, 1U, 0U);
	std::size_t before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, inform));
	ServeStep(host, server);
	VHAL_CHECK_EQ(link.SentCount(), before);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 1U);

	inform.clientAddress = Ipv4Address(192U, 168U, 1U, 77U);
	inform.source = inform.clientAddress;
	VHAL_CHECK(InjectClientMessage(link, inform));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	VHAL_CHECK_EQ(server.GetStatistics().messagesIgnored, 1U);
}


// A reply to a client with ciaddr goes to the client's hardware address, with SendToMac: at once, with no ARP request and no pending slot, and the IP
// destination is ciaddr. Here the client's address is not in the ARP cache, since no ARP reply was ever received for it, and a renewal is acknowledged
// in the same step, as the only frame sent, to the client's MAC address.
static void TestRenewalOfUnknownAddressIsRepliedAtOnceWithoutArp() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterface host(link);
	AddressServer(host);
	Server server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	const Ipv4Address bound(192U, 168U, 1U, 100U);

	ClientMessage discover;
	discover.type = typeDiscover;
	discover.hardware = macA;
	discover.broadcast = false;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	VHAL_CHECK(IpDestinationOf(LastSent(link)) == bound);
	VHAL_CHECK(DestinationOf(LastSent(link)) == macA);

	ClientMessage request = discover;
	request.type = typeRequest;
	request.hasRequested = true;
	request.requested = bound;
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);

	ClientMessage renew;
	renew.type = typeRequest;
	renew.hardware = macA;
	renew.clientAddress = bound;
	renew.broadcast = false;
	std::size_t before = link.SentCount();
	VHAL_CHECK(InjectClientMessage(link, renew));
	ServeStep(host, server);

	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::span<const uint8> frame = LastSent(link);
	VHAL_CHECK(frame[12] == 0x08U && frame[13] == 0x00U);
	VHAL_CHECK_EQ(ReplyTypeOf(frame), typeAcknowledge);
	VHAL_CHECK(DestinationOf(frame) == macA);
	VHAL_CHECK(IpDestinationOf(frame) == bound);
	VHAL_CHECK_EQ(UdpDestinationPortOf(frame), clientPort);
	VHAL_CHECK(ReplyMessageOf(frame).clientAddress == bound);
}


int main() {
	TestPoolMustBeHostAddresses();
	TestStartRefusals();
	TestDiscoverGetsOffer();
	TestOfferToClientWithoutBroadcastFlag();
	TestRouterAndDnsOnlyWhenSet();
	TestClientIdentifierIsEchoed();
	TestSelectingRequestIsAcknowledged();
	TestRequestForAnotherServerIsSilentAndFreesOffer();
	TestRequestWithoutOfferIsNaked();
	TestUnknownClientIsSilentWithoutAuthority();
	TestAuthoritativeAcknowledgesFreeAddressAndNaksTakenOne();
	TestWrongOrOffSubnetRequestIsNaked();
	TestRenewalIsAcknowledgedToClientAddress();
	TestInformAcknowledgesWithoutLease();
	TestDeclineHoldsAddressSixHundredSeconds();
	TestDeclinedClientGetsAnotherAddress();
	TestDeclineOfAnotherClientIsIgnored();
	TestReleaseEndsLeaseAndKeepsBinding();
	TestRelayAndMalformedMessagesAreIgnored();
	TestNonEthernetMessagesAreIgnored();
	TestRequestWithShortServerIdentifierIsMalformed();
	TestInformOffSubnetIsIgnored();
	TestRepeatedRequestGetsAnAck();
	TestAckThatFailsToSendKeepsTheOffer();
	TestDiscoverDuringALease();
	TestRequestAfterTheOfferEnded();
	TestRequestWithoutServerIdentifierAfterTheOfferEnded();
	TestRequestAfterTheSlotWasTaken();
	TestAddressChangeStopsServing();
	TestIdentifierKeysAndFallback();
	TestLongIdentifiersFallBackToHardwareAddress();
	TestIdentifierOfTwentyFourBytesIsTheKey();
	TestShortIdentifiersFallBackToHardwareAddress();
	TestSourceMustBeUnspecifiedOrOnSubnet();
	TestChaddrMustBeUnicast();
	TestCiaddrIsZeroInDiscoverDeclineAndRequests();
	TestSourceOfCiaddrMessagesIsTheirAddress();
	TestInformAddressMustBeAHostAddress();
	TestRenewalOfUnknownAddressIsRepliedAtOnceWithoutArp();
	return VhalCheck::Finish("TestDhcpServer");
}
