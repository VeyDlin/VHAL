#include "InterfaceTestSupport.h"
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The receive path of the interface, frame by frame: the destination filter, the echo that is not answered when it is a broadcast, the
// fragment and the bad checksum that are dropped, and the protocols that are counted as unsupported and not answered.
using namespace InterfaceTest;


// A host with address A on a simulated link whose other end is not polled. The link has its one announcement, which is its first frame.
static void StartAddressedHost(SimulatedLink& link, Host& host) {
	simulatedNowMs = 0U;
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


// Test 10: a frame whose destination MAC is another host's, and a multicast frame, are taken and dropped. Nothing is sent for either.
static void FramesForAnotherMacAndMulticastAreDropped() {
	SimulatedLink link(macA);
	Host host(link);
	StartAddressedHost(link, host);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestOtherMac), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestMulticast), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


// Test 11: an Echo Request to a broadcast address is not answered (RFC 1122 section 3.2.2.6): the directed and the limited broadcast. A unicast
// request to A that came in a broadcast frame is answered. A has no entry for B yet, so the reply waits and an ARP request for B goes out.
static void BroadcastEchoRequestsAreNotAnswered() {
	SimulatedLink link(macA);
	Host host(link);
	StartAddressedHost(link, host);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestDirectedBroadcast), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestLimitedBroadcast), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::limitedBroadcastRequestToA), ResultStatus::ok);
	host.Poll();
	// The request is unicast at the IP layer, so A answers it. The reply goes straight to the request's source MAC, with no ARP request first
	// (replies never use the pending queue): an Echo Reply (ICMP type 0) in IPv4 to B's MAC.
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(1)), 0x0800U);
	VHAL_CHECK(DestinationOf(link.SentFrame(1)) == macB);
	VHAL_CHECK(link.SentFrame(1)[23] == 1U);
	VHAL_CHECK(link.SentFrame(1)[34] == 0U);
}


// Test 12: a fragment is dropped, and nothing is answered, even though it is for us and its checksum verifies.
static void FragmentIsDropped() {
	SimulatedLink link(macA);
	Host host(link);
	StartAddressedHost(link, host);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::fragmentToA), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


// Test 13: a datagram whose IPv4 header checksum does not verify is dropped, and nothing is answered.
static void BadHeaderChecksumIsDropped() {
	SimulatedLink link(macA);
	Host host(link);
	StartAddressedHost(link, host);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::badChecksumToA), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


// The protocols that this stage does not handle are taken and not answered: a UDP datagram to A, and an Echo Reply, which is an ICMP type
// the stage counts and ignores.
static void UnsupportedProtocolAndIgnoredIcmpAreNotAnswered() {
	SimulatedLink link(macA);
	Host host(link);
	StartAddressedHost(link, host);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::udpToA), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoReplyBToA1), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


int main() {
	FramesForAnotherMacAndMulticastAreDropped();
	BroadcastEchoRequestsAreNotAnswered();
	FragmentIsDropped();
	BadHeaderChecksumIsDropped();
	UnsupportedProtocolAndIgnoredIcmpAreNotAnswered();
	return VhalCheck::Finish("TestInterfaceReceive");
}
