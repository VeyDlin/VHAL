#include "InterfaceTestSupport.h"
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The replies of the interface do not depend on ARP. An echo reply goes to the source MAC of the request's frame, at once: it takes no pending
// slot, and it adds no cache entry. So a flood of echo requests from hosts that are not in the cache cannot fill the table where the
// application's own sends wait, and it cannot displace the sends that wait there.
using namespace InterfaceTest;


// An echo request from B's MAC, from a host that the cache does not hold, is answered at once to B's MAC, with no ARP request before the reply.
// Afterwards the pending slot is still free: a send to X starts its own resolution with its own ARP request.
static void EchoFromAnUnknownHostIsAnsweredAtOnce() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	Host host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	VHAL_CHECK_EQ(link.Inject(EchoRequestFrame(macB, addressB, macA, addressA)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(1)), 0x0800U);
	VHAL_CHECK(DestinationOf(link.SentFrame(1)) == macB);
	VHAL_CHECK(link.SentFrame(1)[23] == 1U);
	VHAL_CHECK(link.SentFrame(1)[34] == 0U);

	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	ExpectSent("ARP request for X, with the pending slot still free", link, 2, TcpIpInterfaceVectors::arpRequestForX);
}


// The pending table holds the one send of the application, to X, which waits for ARP. Echo requests from B and from X arrive: both are answered
// at once to their own MACs, and the table is still full, so a second send is refused with busy. When X's ARP reply comes, the queued send
// goes out to X's MAC, which shows that the echo replies did not displace it.
static void EchoRepliesDoNotDisplaceQueuedSends() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	Host host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	const Ipv4Address addressY(192, 168, 1, 51);
	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	VHAL_CHECK_EQ(host.SendIpv4(addressY, protocolIcmp, EchoRequestMessage()), ResultStatus::busy);

	VHAL_CHECK_EQ(link.Inject(EchoRequestFrame(macB, addressB, macA, addressA)), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(EchoRequestFrame(macX, addressX, macA, addressA)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);
	VHAL_CHECK(DestinationOf(link.SentFrame(2)) == macB);
	VHAL_CHECK(DestinationOf(link.SentFrame(3)) == macX);
	VHAL_CHECK(link.SentFrame(2)[34] == 0U);
	VHAL_CHECK(link.SentFrame(3)[34] == 0U);

	// The table is still full with X's send.
	VHAL_CHECK_EQ(host.SendIpv4(addressY, protocolIcmp, EchoRequestMessage()), ResultStatus::busy);

	// X answers the ARP request: the queued send goes out to X's MAC, as an IPv4 frame.
	VHAL_CHECK_EQ(link.Inject(ArpReplyFrame(macX, addressX, macA, addressA)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 5U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(4)), 0x0800U);
	VHAL_CHECK(DestinationOf(link.SentFrame(4)) == macX);
}


int main() {
	EchoFromAnUnknownHostIsAnsweredAtOnce();
	EchoRepliesDoNotDisplaceQueuedSends();
	return VhalCheck::Finish("TestInterfaceReplies");
}
