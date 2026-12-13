#include "InterfaceTestSupport.h"
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The interface's send and receive paths between two hosts on a simulated wire, checked frame by frame against the bytes of
// InterfaceVectors.h. A pings B: the first echo waits for the ARP reply (RFC 826), the second uses the cache. Off-link traffic goes to the
// gateway's MAC, a missing gateway is refused, and the broadcast destinations need no ARP.
using namespace InterfaceTest;


// A pings B with no cache entry, and the frames of the exchange are checked byte for byte. Returns with the pair in the state after the
// echo reply has been taken by A.
static void PingWithAnArpRequest(HostPair& pair) {
	VHAL_CHECK_EQ(pair.a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 1U);
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 1U);
	ExpectSent("gratuitous ARP of A", pair.linkA, 0, TcpIpInterfaceVectors::gratuitousA);
	ExpectSent("gratuitous ARP of B", pair.linkB, 0, TcpIpInterfaceVectors::gratuitousB);

	// No cache entry for B: the echo request waits in the pending table, and an ARP request goes out.
	VHAL_CHECK_EQ(pair.a.SendIpv4(addressB, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 2U);
	ExpectSent("ARP request of A for B", pair.linkA, 1, TcpIpInterfaceVectors::arpRequestForB);

	// B takes the gratuitous ARP, which is not about B, and the request, which is about B: it learns A and answers.
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.linkB.QueuedCount(), 0U);
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 2U);
	ExpectSent("ARP reply of B to A", pair.linkB, 1, TcpIpInterfaceVectors::arpReplyFromB);

	// A takes the gratuitous ARP of B, then the reply: it learns B, and the waiting echo request goes out.
	pair.a.Poll();
	VHAL_CHECK_EQ(pair.linkA.QueuedCount(), 0U);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 3U);
	ExpectSent("echo request of A to B", pair.linkA, 2, TcpIpInterfaceVectors::echoRequestAToB1);

	// B takes the echo request and answers from its own address, to A's MAC.
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 3U);
	ExpectSent("echo reply of B to A", pair.linkB, 2, TcpIpInterfaceVectors::echoReplyBToA1);

	// The reply comes back to A. An Echo Reply is not handled in this stage, so it is taken and ignored.
	pair.a.Poll();
	VHAL_CHECK_EQ(pair.linkA.QueuedCount(), 0U);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 3U);
}


// Test 1: the first ping. The ARP request, the reply, the echo request sent from the pending table, and the echo reply, byte for byte.
static void FirstPingResolvesAndExchangesEchoes() {
	simulatedNowMs = 0U;
	HostPair pair;
	PingWithAnArpRequest(pair);
}


// Test 2: the second ping uses the cache. The echo request goes out at once, with no ARP frame before it, and the reply is answered at once.
static void SecondPingUsesTheCacheWithoutArp() {
	simulatedNowMs = 0U;
	HostPair pair;
	PingWithAnArpRequest(pair);

	VHAL_CHECK_EQ(pair.a.SendIpv4(addressB, protocolIcmp, EchoRequestTwoMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 4U);
	ExpectSent("second echo request of A to B", pair.linkA, 3, TcpIpInterfaceVectors::echoRequestAToB2);

	pair.b.Poll();
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 4U);
	ExpectSent("second echo reply of B to A", pair.linkB, 3, TcpIpInterfaceVectors::echoReplyBToA2);

	pair.a.Poll();
	VHAL_CHECK_EQ(pair.linkA.QueuedCount(), 0U);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 4U);
}


// Test 4: a destination off the subnet goes to the gateway. A sends to 10.0.0.5 through B; the ARP request is for B, and the frame that
// follows goes to B's MAC with the IPv4 destination 10.0.0.5.
static void OffLinkTrafficGoesToTheGatewayMac() {
	simulatedNowMs = 0U;
	HostPair pair;
	VHAL_CHECK_EQ(pair.a.SetAddress(addressA, netmask24, addressB), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	const Ipv4Address offLink(10, 0, 0, 5);
	VHAL_CHECK_EQ(pair.a.SendIpv4(offLink, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 2U);
	ExpectSent("ARP request of A for the gateway", pair.linkA, 1, TcpIpInterfaceVectors::arpRequestForB);

	pair.b.Poll();
	pair.a.Poll();
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 3U);
	ExpectSent("off-link echo request to the gateway", pair.linkA, 2, TcpIpInterfaceVectors::offLinkRequest);
	VHAL_CHECK(DestinationOf(pair.linkA.SentFrame(2)) == macB);
}


// Test 5: with no gateway, a destination off the subnet is refused with networkIsUnreachable. Nothing is sent, and nothing waits for ARP.
static void OffLinkWithoutGatewayIsRefused() {
	simulatedNowMs = 0U;
	HostPair pair;
	VHAL_CHECK_EQ(pair.a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	const Ipv4Address offLink(10, 0, 0, 5);
	VHAL_CHECK_EQ(pair.a.SendIpv4(offLink, protocolIcmp, EchoRequestMessage()), ResultStatus::networkIsUnreachable);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 1U);

	simulatedNowMs = 5000U;
	pair.a.Poll();
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 1U);
}


// Test 6: a limited broadcast and the directed broadcast of the subnet go to the broadcast MAC address, and no ARP request is sent for them.
static void BroadcastDestinationsNeedNoArp() {
	simulatedNowMs = 0U;
	HostPair pair;
	VHAL_CHECK_EQ(pair.a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	const Ipv4Address limited(255, 255, 255, 255);
	const Ipv4Address directed(192, 168, 1, 255);
	VHAL_CHECK_EQ(pair.a.SendIpv4(limited, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 2U);
	ExpectSent("limited broadcast echo request", pair.linkA, 1, TcpIpInterfaceVectors::limitedBroadcastRequest);

	VHAL_CHECK_EQ(pair.a.SendIpv4(directed, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkA.SentCount(), 3U);
	ExpectSent("directed broadcast echo request", pair.linkA, 2, TcpIpInterfaceVectors::directedBroadcastRequest);
}


int main() {
	FirstPingResolvesAndExchangesEchoes();
	SecondPingUsesTheCacheWithoutArp();
	OffLinkTrafficGoesToTheGatewayMac();
	OffLinkWithoutGatewayIsRefused();
	BroadcastDestinationsNeedNoArp();
	return VhalCheck::Finish("TestInterfacePing");
}
