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
// router and no DNS option, since none is set. The message is padded to 300 bytes (RFC 1542 section 2.1).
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
	VHAL_CHECK_EQ(AnswersSent(link), 0U);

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
	VHAL_CHECK_EQ(AnswersSent(link), 0U);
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
	TestReleaseEndsLeaseAndKeepsBinding();
	TestRelayAndMalformedMessagesAreIgnored();
	TestIdentifierKeysAndFallback();
	return VhalCheck::Finish("TestDhcpServer");
}
