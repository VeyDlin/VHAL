#include "DhcpTestSupport.h"
#include <Protocols/Network/TcpIp/DhcpClient.h>
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The lease timers of the DHCP client on a simulated wire: the renewal at T1 with a unicast to the server, the retry of a renewal no sooner than
// 60 seconds, the rebinding at T2 with a broadcast, the expiry that drops the address, the 60-second floor, the infinite lease, the release, and
// the backoff of the first exchange with its jitter. Times are the simulated clock's, in milliseconds.
using namespace DhcpTest;
using namespace InterfaceTest;


namespace Protocol = TcpIp;


// The transaction identifiers that the renewals draw, in the order the client draws them.
constexpr uint32 renewTransaction = 0x0A0B0C0DU;
constexpr uint32 rebindTransaction = 0x0C0C0C0CU;


// Starts the client at time 0 and takes the lease of the given ACK: DISCOVER, OFFER, REQUEST, ACK. The random values queued are the transaction
// identifier and the two retransmission jitters of the first exchange, so the renewal's identifier is the next one drawn.
static void Acquire(SimulatedLink& link, DhcpInterface& networkInterface, DhcpClientType& client, std::span<const uint8> acknowledgement) {
	VHAL_CHECK_EQ(client.Start(), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(Vectors::offerFrame), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.Inject(acknowledgement), ResultStatus::ok);
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::bound);
}


// The server's MAC address is learned from its ARP request: a unicast to the server needs it, and the ARP cache forgets it after 300 seconds.
static void TeachServerMac(SimulatedLink& link, DhcpInterface& networkInterface, DhcpClientType& client) {
	VHAL_CHECK_EQ(link.Inject(Vectors::serverArpRequest), ResultStatus::ok);
	Step(networkInterface, client);
}


// A renewal or rebinding request: a REQUEST with the client's address in ciaddr, the transaction given, no requested address or server identifier
// (RFC 2131 section 4.3.2 and 4.4.5). A renewal is unicast to the server; a rebinding is broadcast with the broadcast flag set.
static void ExpectRenewalRequest(SimulatedLink& link, std::size_t index, bool rebinding, uint32 transaction) {
	std::span<const uint8> frame = link.SentFrame(index);
	const MacAddress broadcastMac{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
	VHAL_CHECK_EQ(Protocol::DhcpMessageType::request, MessageTypeOf(frame));
	VHAL_CHECK_EQ(TransactionOf(frame), transaction);
	VHAL_CHECK(ClientAddressOf(frame) == addressA);
	VHAL_CHECK(DestinationOf(frame) == (rebinding ? broadcastMac : macB));
	VHAL_CHECK(IpDestinationOf(frame) == (rebinding ? Ipv4Address(255, 255, 255, 255) : addressB));
	VHAL_CHECK_EQ((frame[52] & 0x80U) != 0U, rebinding);

	Result<Protocol::DhcpMessage> decoded = Protocol::DhcpMessage::Decode(frame.subspan(42U));
	VHAL_CHECK(decoded.IsOk());
	std::span<const uint8> value;
	VHAL_CHECK(!decoded.Value().options.Find(Protocol::DhcpOptionCode::requestedAddress, value));
	VHAL_CHECK(!decoded.Value().options.Find(Protocol::DhcpOptionCode::serverIdentifier, value));
}


// Test 6: with the lease of 86400 seconds, T1 is 43200 seconds. At T1 the client goes to RENEWING and sends a REQUEST unicast to the server
// (RFC 2131 section 4.4.5). Its retry is no sooner than 60 seconds, and half the time to T2 is longer than that, so the retry comes 16200 seconds
// after T1 and not before. The server's MAC is taught again one second before T1, since the ARP cache forgets it after 300 seconds.
static void RenewalIsUnicastAndRetriedNoSooner() {
	simulatedNowMs = 0U;
	ResetRandom();
	ResetEvents();
	QueueRandom(0x12345678U);
	QueueRandom(1000U);
	QueueRandom(1000U);
	QueueRandom(renewTransaction);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	client.SetEventHandler(&RecordEvent);
	Acquire(link, networkInterface, client, Vectors::ackFrame);
	VHAL_CHECK_EQ(link.SentCount(), 3U);

	// t=43199 s: the server's ARP request teaches its MAC; the interface answers it, so that is one frame more.
	simulatedNowMs = 43199000U;
	TeachServerMac(link, networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 4U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(3)), 0x0806U);

	// t=43200 s: T1. The client is RENEWING and the REQUEST is unicast to the server's MAC.
	simulatedNowMs = 43200000U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::renewing);
	VHAL_CHECK(networkInterface.GetAddress() == addressA);
	VHAL_CHECK_EQ(link.SentCount(), 5U);
	ExpectRenewalRequest(link, 4, false, renewTransaction);

	// t=59399 s: the retry is not due yet, since it comes 16200 seconds after T1 at 59400 s. The server's ARP entry was last used at T1, so it has
	// aged out by now; the MAC is taught again before the retry, and that reply is one frame more.
	simulatedNowMs = 59399000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 5U);
	VHAL_CHECK_EQ(client.GetStatistics().retransmissions, 0U);
	TeachServerMac(link, networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 6U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(5)), 0x0806U);

	// t=59400 s: the retry goes out, unicast again with the same transaction.
	simulatedNowMs = 59400000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 7U);
	VHAL_CHECK_EQ(client.GetStatistics().retransmissions, 1U);
	ExpectRenewalRequest(link, 6, false, renewTransaction);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::renewing);
	VHAL_CHECK_EQ(eventCount, 1U);
}


// Test 7: T2 is 75600 seconds. A renewing client that has no answer goes to REBINDING at T2 and sends its REQUEST broadcast, from any server
// (RFC 2131 section 4.4.5); no ARP is needed for a broadcast. At the expiry, 86400 seconds, the lease is lost: the address is cleared, the event
// is raised and the client restarts with a DHCPDISCOVER from 0.0.0.0 that is broadcast. The lost count is one.
static void RebindingBroadcastsThenExpiryDropsTheLease() {
	simulatedNowMs = 0U;
	ResetRandom();
	ResetEvents();
	QueueRandom(0x12345678U);
	QueueRandom(1000U);
	QueueRandom(1000U);
	QueueRandom(renewTransaction);
	QueueRandom(rebindTransaction);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	client.SetEventHandler(&RecordEvent);
	Acquire(link, networkInterface, client, Vectors::ackFrame);
	simulatedNowMs = 43199000U;
	TeachServerMac(link, networkInterface, client);
	simulatedNowMs = 43200000U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::renewing);

	// t=75600 s: T2. The client is REBINDING, and its REQUEST is broadcast.
	simulatedNowMs = 75600000U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::rebinding);
	VHAL_CHECK(networkInterface.GetAddress() == addressA);
	ExpectRenewalRequest(link, 5, true, rebindTransaction);

	// t=86400 s: the lease expires. The address is cleared, the client restarts, and a DISCOVER goes out broadcast from 0.0.0.0.
	simulatedNowMs = 86400000U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::selecting);
	VHAL_CHECK(!networkInterface.HasAddress());
	VHAL_CHECK_EQ(client.GetStatistics().leasesLost, 1U);
	VHAL_CHECK_EQ(eventCount, 2U);
	VHAL_CHECK(eventLog[1] == Protocol::DhcpEvent::lost);
	VHAL_CHECK_EQ(link.SentCount(), 7U);
	VHAL_CHECK_EQ(MessageTypeOf(link.SentFrame(6)), Protocol::DhcpMessageType::discover);
	VHAL_CHECK(IpDestinationOf(link.SentFrame(6)) == Ipv4Address(255, 255, 255, 255));
}


// Test 8: a lease below 60 seconds is raised to 60. With a 30-second lease the client renews at 30 seconds (T1 is half of 60) and rebinds at 52.5
// seconds (T2 is seven eighths), and the lease ends at 60 seconds. The ACK carries no T1 or T2, so both are the defaults.
static void ShortLeaseIsRaisedToSixtySeconds() {
	simulatedNowMs = 0U;
	ResetRandom();
	ResetEvents();
	QueueRandom(0x12345678U);
	QueueRandom(1000U);
	QueueRandom(1000U);
	QueueRandom(renewTransaction);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	client.SetEventHandler(&RecordEvent);
	Acquire(link, networkInterface, client, Vectors::acknowledgementLease30);
	simulatedNowMs = 29000U;
	TeachServerMac(link, networkInterface, client);

	simulatedNowMs = 29999U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::bound);

	simulatedNowMs = 30000U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::renewing);

	simulatedNowMs = 52500U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::rebinding);

	simulatedNowMs = 60000U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::selecting);
	VHAL_CHECK(!networkInterface.HasAddress());
	VHAL_CHECK_EQ(client.GetStatistics().leasesLost, 1U);
}


// Test 9: an infinite lease (0xFFFFFFFF) never renews, rebinds or expires. After forty days the client is still BOUND, the address is still set,
// and nothing has been sent since the gratuitous ARP.
static void InfiniteLeaseNeverTimesOut() {
	simulatedNowMs = 0U;
	ResetRandom();
	ResetEvents();
	QueueRandom(0x12345678U);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	client.SetEventHandler(&RecordEvent);
	Acquire(link, networkInterface, client, Vectors::acknowledgementInfiniteLease);
	VHAL_CHECK_EQ(link.SentCount(), 3U);

	simulatedNowMs = 3456000000U;
	Step(networkInterface, client);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::bound);
	VHAL_CHECK(networkInterface.GetAddress() == addressA);
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	VHAL_CHECK_EQ(client.GetStatistics().leasesLost, 0U);
	VHAL_CHECK_EQ(eventCount, 1U);
}


// Test 10: Release() sends a DHCPRELEASE unicast to the server, with the client's address in ciaddr and the server identifier, then clears the
// address and stops the client. A second Release() is notReady, and Poll() does nothing once the client has stopped.
static void ReleaseSendsAReleaseThenStops() {
	simulatedNowMs = 0U;
	ResetRandom();
	QueueRandom(0x12345678U);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	Acquire(link, networkInterface, client, Vectors::ackFrame);
	TeachServerMac(link, networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 4U);

	simulatedNowMs = 1000U;
	VHAL_CHECK_EQ(client.Release(), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 5U);
	std::span<const uint8> frame = link.SentFrame(4);
	VHAL_CHECK_EQ(MessageTypeOf(frame), Protocol::DhcpMessageType::release);
	VHAL_CHECK(DestinationOf(frame) == macB);
	VHAL_CHECK(ClientAddressOf(frame) == addressA);
	VHAL_CHECK(!networkInterface.HasAddress());
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::init);

	VHAL_CHECK_EQ(client.Release(), ResultStatus::notReady);
	simulatedNowMs = 5000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 5U);
}


// Test 11: the first exchange backs off as RFC 2131 section 4.1 gives it: 4 seconds, doubling to 64, and the jitter is added. With a jitter of
// zero (the queued 0 is a minus one second offset) the sends are at 0, 3, 11, 27, 59, 123 seconds, and after the sixth send the client restarts
// with a new transaction identifier at 187 seconds. The retransmissions counted are the five after the first send.
static void FirstExchangeBacksOffWithJitter() {
	simulatedNowMs = 0U;
	ResetRandom();
	QueueRandom(0x12345678U);
	QueueRandom(0U);

	SimulatedLink link(macA);
	DhcpInterface networkInterface(link);
	DhcpClientType client(networkInterface, &NextRandom);
	VHAL_CHECK_EQ(client.Start(), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	simulatedNowMs = 2999U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	simulatedNowMs = 3000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	VHAL_CHECK_EQ(TransactionOf(link.SentFrame(1)), 0x12345678U);

	simulatedNowMs = 11000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 3U);

	simulatedNowMs = 27000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 4U);

	simulatedNowMs = 59000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 5U);

	simulatedNowMs = 123000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 6U);
	VHAL_CHECK_EQ(client.GetStatistics().retransmissions, 5U);

	simulatedNowMs = 186999U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 6U);

	simulatedNowMs = 187000U;
	Step(networkInterface, client);
	VHAL_CHECK_EQ(link.SentCount(), 7U);
	VHAL_CHECK(client.GetState() == Protocol::DhcpState::selecting);
	VHAL_CHECK(TransactionOf(link.SentFrame(6)) != 0x12345678U);
	VHAL_CHECK_EQ(MessageTypeOf(link.SentFrame(6)), Protocol::DhcpMessageType::discover);
}


int main() {
	RenewalIsUnicastAndRetriedNoSooner();
	RebindingBroadcastsThenExpiryDropsTheLease();
	ShortLeaseIsRaisedToSixtySeconds();
	InfiniteLeaseNeverTimesOut();
	ReleaseSendsAReleaseThenStops();
	FirstExchangeBacksOffWithJitter();
	return VhalCheck::Finish("TestDhcpLease");
}
