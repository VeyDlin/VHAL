#include "DhcpTestSupport.h"
#include <Protocols/Network/TcpIp/DhcpClient.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The DHCP client on a simulated wire: the exchange of DISCOVER, OFFER, REQUEST and ACK, every frame checked byte for byte, the replies that are
// ignored (another transaction, another client, another server), the NAK that restarts the exchange, and the socket that must not send while
// the interface has no address. The random function is queued by each test, so the transaction identifiers are known.
using namespace DhcpTest;
using namespace InterfaceTest;


// Test 1: a complete exchange. DISCOVER goes out from 0.0.0.0 to the broadcast address with the transaction 0x12345678, and the OFFER brings the
// REQUEST, which the ACK answers. The address is set with a gratuitous ARP, and the client is bound with the DNS servers of the lease.
static void ExchangeBindsTheLeaseFrameByFrame() {
	simulatedNowMs = 0U;
	ResetRandom();
	ResetEvents();
	QueueRandom(0x12345678U);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	client.SetEventHandler(&RecordEvent);

	VHAL_CHECK_EQ(client.Start(), ResultStatus::ok);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::selecting);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
	ExpectSent("DHCPDISCOVER", link, 0, Vectors::discoverFrame);

	VHAL_CHECK_EQ(link.Inject(Vectors::offerFrame), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::requesting);
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	ExpectSent("DHCPREQUEST", link, 1, Vectors::requestFrame);

	VHAL_CHECK_EQ(link.Inject(Vectors::ackFrame), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::bound);
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	ExpectSent("gratuitous ARP for the leased address", link, 2, Vectors::gratuitousArpFrame);

	VHAL_CHECK(networkInterface.HasAddress());
	VHAL_CHECK(networkInterface.GetAddress() == addressA);
	VHAL_CHECK(networkInterface.GetNetmask() == netmask24);
	VHAL_CHECK(networkInterface.GetGateway() == addressB);

	std::span<const Ipv4Address> dnsServers = client.GetDnsServers();
	VHAL_CHECK_EQ(dnsServers.size(), 2U);
	VHAL_CHECK(dnsServers[0] == Ipv4Address(8, 8, 8, 8));
	VHAL_CHECK(dnsServers[1] == Ipv4Address(1, 1, 1, 1));

	VHAL_CHECK_EQ(eventCount, 1U);
	VHAL_CHECK(eventLog[0] == TcpIp::DhcpEvent::bound);
}


// Test 2: an OFFER whose transaction is not ours is ignored and counted as a wrong transaction; the client stays in SELECTING and sends nothing.
// An OFFER for another hardware address is counted as a wrong client. Neither changes the interface.
static void RepliesForAnotherTransactionOrClientAreIgnored() {
	simulatedNowMs = 0U;
	ResetRandom();
	QueueRandom(0x12345678U);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	VHAL_CHECK_EQ(client.Start(), ResultStatus::ok);

	VHAL_CHECK_EQ(link.Inject(Vectors::offerOtherTransaction), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::selecting);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
	VHAL_CHECK_EQ(client.GetStatistics().repliesWrongTransaction, 1U);

	VHAL_CHECK_EQ(link.Inject(Vectors::offerOtherClient), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::selecting);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
	VHAL_CHECK_EQ(client.GetStatistics().repliesWrongClient, 1U);
	VHAL_CHECK(!networkInterface.HasAddress());
}


// Test 3: in REQUESTING, an ACK from a server other than the one selected is ignored: the interface gets no address, the state stays REQUESTING,
// and the reply is counted as from another server. The selected server's ACK is taken after it.
static void AcknowledgementFromAnotherServerIsIgnoredWhileRequesting() {
	simulatedNowMs = 0U;
	ResetRandom();
	QueueRandom(0x12345678U);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	VHAL_CHECK_EQ(client.Start(), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(Vectors::offerFrame), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::requesting);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	VHAL_CHECK_EQ(link.Inject(Vectors::ackOtherServer), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::requesting);
	VHAL_CHECK(!networkInterface.HasAddress());
	VHAL_CHECK_EQ(client.GetStatistics().repliesOtherServer, 1U);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	VHAL_CHECK_EQ(link.Inject(Vectors::ackFrame), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::bound);
	VHAL_CHECK(networkInterface.GetAddress() == addressA);
}


// Test 4: a NAK from the selected server clears the address and restarts the client from INIT: a new DHCPDISCOVER goes out with a new transaction
// identifier, and the state is SELECTING again. The NAK is counted and the event is raised.
static void NegativeAcknowledgementRestartsWithANewDiscover() {
	simulatedNowMs = 0U;
	ResetRandom();
	ResetEvents();
	QueueRandom(0x12345678U);
	QueueRandom(1000U);
	QueueRandom(1000U);
	QueueRandom(0x0BADBEEFU);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	client.SetEventHandler(&RecordEvent);
	VHAL_CHECK_EQ(client.Start(), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(Vectors::offerFrame), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	VHAL_CHECK_EQ(link.Inject(Vectors::negativeAcknowledgement), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == TcpIp::DhcpState::selecting);
	VHAL_CHECK(!networkInterface.HasAddress());
	VHAL_CHECK_EQ(client.GetStatistics().negativeAcknowledgementsReceived, 1U);
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	VHAL_CHECK_EQ(MessageTypeOf(link.SentFrame(2)), TcpIp::DhcpMessageType::discover);
	VHAL_CHECK_EQ(TransactionOf(link.SentFrame(2)), 0x0BADBEEFU);
	VHAL_CHECK_EQ(eventCount, 1U);
	VHAL_CHECK(eventLog[0] == TcpIp::DhcpEvent::negativeAcknowledged);
}


// Test 5: while the interface has no address, an ordinary UDP socket cannot send: its SendTo is notReady, to the server and to the broadcast
// address alike. Only the DHCP socket sends from 0.0.0.0, and the client's Start() refuses a second start with busy.
static void OrdinarySocketCannotSendWithoutAnAddress() {
	simulatedNowMs = 0U;
	ResetRandom();
	QueueRandom(0x12345678U);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	VHAL_CHECK_EQ(client.Start(), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Start(), ResultStatus::busy);
	VHAL_CHECK(!networkInterface.HasAddress());

	Result<TcpIp::UdpSocket> ordinary = networkInterface.OpenUdp(5000U);
	VHAL_CHECK(ordinary.IsOk());
	const std::array<uint8, 4> payload{ 1U, 2U, 3U, 4U };
	VHAL_CHECK_EQ(networkInterface.SendTo(ordinary.Value(), { addressB, 67U }, payload), ResultStatus::notReady);

	// A socket that does not allow broadcast is refused before the address is looked at; one that allows it gets notReady, as the other sends.
	VHAL_CHECK_EQ(networkInterface.SendTo(ordinary.Value(), { Ipv4Address(255, 255, 255, 255), 67U }, payload), ResultStatus::permissionDenied);
	VHAL_CHECK_EQ(networkInterface.CloseUdp(ordinary.Value()), ResultStatus::ok);
	Result<TcpIp::UdpSocket> broadcasting = networkInterface.OpenUdp(5001U, true);
	VHAL_CHECK(broadcasting.IsOk());
	VHAL_CHECK_EQ(networkInterface.SendTo(broadcasting.Value(), { Ipv4Address(255, 255, 255, 255), 67U }, payload), ResultStatus::notReady);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


int main() {
	ExchangeBindsTheLeaseFrameByFrame();
	RepliesForAnotherTransactionOrClientAreIgnored();
	AcknowledgementFromAnotherServerIsIgnoredWhileRequesting();
	NegativeAcknowledgementRestartsWithANewDiscover();
	OrdinarySocketCannotSendWithoutAnAddress();
	return VhalCheck::Finish("TestDhcpClient");
}
