#include "InterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The source check of the IPv4 receive path (RFC 1122 section 3.2.1.3): a datagram whose source is a broadcast, 0.0.0.0, multicast, class E or
// loopback is dropped and counted in framesBadSource, before the ICMP handler sees it. Such a datagram cannot draw a reply: an echo request
// from a spoofed broadcast source would otherwise be answered to the whole subnet.
using namespace InterfaceTest;


// The interface with its counters, on the simulated clock. It is the one of TestInterfaceStatistics, which is not shared.
inline constexpr auto BuildSourceInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Statistics();
}


using SourceInterfaceType = TcpIp::Interface<&BuildSourceInterface>;


class SourceHost : public SourceInterfaceType {
public:
	using SourceInterfaceType::SourceInterfaceType;
	using SourceInterfaceType::SendIpv4;
};


// Each source class is injected as an echo request to A, in a frame from B's MAC, and each one is dropped and counted. The gratuitous ARP of
// SetAddress is the only frame sent, so no reply went out.
static void BadSourcesAreDroppedAndCounted() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	SourceHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	const Ipv4Address sources[] = {
		Ipv4Address(255, 255, 255, 255),
		Ipv4Address(192, 168, 1, 255),
		Ipv4Address(0, 0, 0, 0),
		Ipv4Address(224, 0, 0, 1),
		Ipv4Address(240, 0, 0, 1),
		Ipv4Address(127, 0, 0, 1)
	};

	for (const Ipv4Address& source : sources) {
		VHAL_CHECK_EQ(link.Inject(EchoRequestFrame(macB, source, macA, addressA)), ResultStatus::ok);
	}

	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	const TcpIp::InterfaceStatistics counts = host.GetStatistics();
	VHAL_CHECK_EQ(counts.framesBadSource, 6U);
	VHAL_CHECK_EQ(counts.echoRepliesSent, 0U);
	VHAL_CHECK_EQ(counts.icmpIgnored, 0U);
}


// A datagram from a unicast source of ours is not refused by the check: the echo from B is answered, and the reply goes to B's MAC.
static void UnicastSourceIsStillAnswered() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	SourceHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	VHAL_CHECK_EQ(link.Inject(EchoRequestFrame(macB, addressB, macA, addressA)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	VHAL_CHECK(DestinationOf(link.SentFrame(1)) == macB);

	const TcpIp::InterfaceStatistics counts = host.GetStatistics();
	VHAL_CHECK_EQ(counts.framesBadSource, 0U);
	VHAL_CHECK_EQ(counts.echoRepliesSent, 1U);
}


int main() {
	BadSourcesAreDroppedAndCounted();
	UnicastSourceIsStillAnswered();
	return VhalCheck::Finish("TestInterfaceSource");
}
