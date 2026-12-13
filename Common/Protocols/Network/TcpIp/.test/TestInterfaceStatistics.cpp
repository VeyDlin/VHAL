#include "InterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>


// The counters of Statistics(). A host takes a fixed sequence of frames, and each counter is checked against the count of its event. The
// size of the interface is pinned too: without Statistics() the interface is the size it was before the module, and with it the counters are
// added.
using namespace InterfaceTest;


// The builder with Statistics() chosen, on the same simulated clock.
inline constexpr auto BuildStatisticsInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Statistics();
}


using StatisticsInterfaceType = TcpIp::Interface<&BuildStatisticsInterface>;


class StatisticsHost : public StatisticsInterfaceType {
public:
	using StatisticsInterfaceType::StatisticsInterfaceType;
	using StatisticsInterfaceType::SendIpv4;
};


// The sizes on the 64-bit host with one transmit buffer and one pending slot: two buffers of 1514 bytes (3028) and the state of the interface,
// 148 bytes without the counters. The 16 counters take 64 bytes. Without Statistics() the interface keeps its size; a change to it must be
// made here on purpose.
static_assert(sizeof(void*) != 8U || sizeof(InterfaceType) == 3176U, "TcpIp: the interface without Statistics() must be 3176 bytes");
static_assert(sizeof(void*) != 8U || sizeof(StatisticsInterfaceType) == 3240U, "TcpIp: the interface with Statistics() must be 3240 bytes");
static_assert(sizeof(void*) != 8U || sizeof(TcpIp::InterfaceStatistics) == 64U, "TcpIp: the counters must be 16 uint32 values");


static void CountsEachEventOnce() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	StatisticsHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	// Two frames that are not for this host: another MAC, and multicast.
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestOtherMac), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestMulticast), ResultStatus::ok);
	host.Poll();

	// A frame too short for an Ethernet header: malformed.
	std::array<uint8, 10> shortFrame{};
	VHAL_CHECK_EQ(link.Inject(shortFrame), ResultStatus::ok);
	host.Poll();

	// An IEEE 802.3 length field where the EtherType is: unsupported.
	std::array<uint8, 60> lengthFrame = TcpIpInterfaceVectors::echoRequestBToA1;
	lengthFrame[12] = 0x00;
	lengthFrame[13] = 0x2E;
	VHAL_CHECK_EQ(link.Inject(lengthFrame), ResultStatus::ok);
	host.Poll();

	// An ARP packet of hardware type 6 instead of Ethernet: unsupported.
	std::array<uint8, 60> hardwareFrame = TcpIpInterfaceVectors::arpRequestForA;
	hardwareFrame[15] = 0x06;
	VHAL_CHECK_EQ(link.Inject(hardwareFrame), ResultStatus::ok);
	host.Poll();

	// UDP to A, unsupported, and then the frames of the malformed kind: a bad header checksum, and a fragment.
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::udpToA), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::badChecksumToA), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::fragmentToA), ResultStatus::ok);
	host.Poll();

	// B's reply teaches A the address of B. Then B's echo request is answered at once, which is an echo reply sent.
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::arpReplyFromB), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestBToA1), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	// The reply is A's own, so it is checked by its fields: an IPv4 frame to B's MAC, protocol ICMP, an echo reply.
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(1)), 0x0800U);
	VHAL_CHECK(DestinationOf(link.SentFrame(1)) == macB);
	VHAL_CHECK(link.SentFrame(1)[23] == 1U);
	VHAL_CHECK(link.SentFrame(1)[34] == 0U);

	// B asks who has A: one ARP request received and one reply sent. An Echo Reply to A is an ICMP type that is ignored, and so is a
	// directed broadcast echo request.
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::arpRequestForA), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoReplyBToA1), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestDirectedBroadcast), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 3U);

	// The answer to B's request is A's own ARP reply, so it is checked by its fields: an ARP reply (operation 2) to B's MAC.
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(2)), 0x0806U);
	VHAL_CHECK(DestinationOf(link.SentFrame(2)) == macB);
	VHAL_CHECK(link.SentFrame(2)[21] == 2U);

	// A send to X waits for ARP: the request goes out at once, and again at 1000 and 2000. At 3000 the packet is dropped and counted.
	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	ExpectSent("ARP request for X, first", link, 3, TcpIpInterfaceVectors::arpRequestForX);
	simulatedNowMs = 1000U;
	host.Poll();
	simulatedNowMs = 2000U;
	host.Poll();
	simulatedNowMs = 3000U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 6U);

	const TcpIp::InterfaceStatistics counts = host.GetStatistics();
	VHAL_CHECK_EQ(counts.framesReceived, 13U);
	VHAL_CHECK_EQ(counts.framesNotForUs, 2U);
	VHAL_CHECK_EQ(counts.framesMalformed, 1U);
	VHAL_CHECK_EQ(counts.framesBadChecksum, 1U);
	VHAL_CHECK_EQ(counts.framesFragment, 1U);
	VHAL_CHECK_EQ(counts.framesUnsupported, 3U);
	VHAL_CHECK_EQ(counts.arpRequestsSent, 4U);
	VHAL_CHECK_EQ(counts.arpRepliesSent, 1U);
	VHAL_CHECK_EQ(counts.arpRequestsReceived, 1U);
	VHAL_CHECK_EQ(counts.arpRepliesReceived, 1U);
	VHAL_CHECK_EQ(counts.echoRepliesSent, 1U);
	VHAL_CHECK_EQ(counts.icmpIgnored, 2U);
	VHAL_CHECK_EQ(counts.pendingPacketsDropped, 1U);
}


int main() {
	CountsEachEventOnce();
	std::printf("sizeof(Interface) %zu, sizeof(Interface with Statistics()) %zu\n", sizeof(InterfaceType), sizeof(StatisticsInterfaceType));
	return VhalCheck::Finish("TestInterfaceStatistics");
}
