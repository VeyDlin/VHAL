#include "InterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>


// The ARP behaviour of the interface: the cache's lifetime and its replacement, the retries of a resolution, the full pending table, and the
// gratuitous announcement, which updates a cache entry and adds none. The clock is the simulated one, moved by each test.
using namespace InterfaceTest;


// An interface with a two-entry cache, so that replacement can be seen, and four waiting packets.
using SmallCacheType = TcpIp::Interface<+[]{ return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().ArpCache(2U).ArpPending(4U); }>;


class SmallCacheHost : public SmallCacheType {
public:
	using SmallCacheType::SmallCacheType;
	using SmallCacheType::SendIpv4;
};


// The MAC address 02:00:00:00:00:xx, for the hosts that a test invents.
static MacAddress MacOf(uint8 last) {
	MacAddress result{ { 0x02, 0x00, 0x00, 0x00, 0x00, last } };
	return result;
}


// Test 3: the cache lives 300 seconds from its last use, and a full table replaces its least recently used entry. X is learned at 0, and it
// is used at 1000, so it is younger than Y, which was learned at 0 and never used again. Z, learned at 2000, takes Y's place. Z's use at
// 300999 keeps it alive past X's expiry, and X, last used at 1000, has aged its 300 seconds at 301000.
static void CacheAgesAndReplacesTheLeastRecentlyUsed() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	SmallCacheHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	const Ipv4Address addressY(192, 168, 1, 51);
	const Ipv4Address addressZ(192, 168, 1, 52);
	const std::array<uint8, 60> replyX = ArpReplyFrame(macX, addressX, macA, addressA);
	const std::array<uint8, 60> replyY = ArpReplyFrame(MacOf(0x33), addressY, macA, addressA);
	const std::array<uint8, 60> replyZ = ArpReplyFrame(MacOf(0x34), addressZ, macA, addressA);

	VHAL_CHECK_EQ(link.Inject(replyX), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(replyY), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	// t=1000: a send to X finds it, so it goes out at once as an IPv4 frame, and X's last use is 1000.
	simulatedNowMs = 1000U;
	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(1)), 0x0800U);
	VHAL_CHECK(DestinationOf(link.SentFrame(1)) == macX);

	// t=2000: Z is learned into a full table. Y has the oldest last use, 0, so Y is the one replaced.
	simulatedNowMs = 2000U;
	VHAL_CHECK_EQ(link.Inject(replyZ), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(host.SendIpv4(addressY, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(2)), 0x0806U);

	// t=300999: Z was learned at 2000, so it is live, and a send to it goes out at once. The send is a use: Z lives on from 300999.
	simulatedNowMs = 300999U;
	VHAL_CHECK_EQ(host.SendIpv4(addressZ, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 4U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(3)), 0x0800U);
	VHAL_CHECK(DestinationOf(link.SentFrame(3)) == MacOf(0x34));

	// t=301000: X was last used at 1000, so 300 seconds have passed and it is gone: a send to X needs ARP. Z, used at 300999, is still live.
	simulatedNowMs = 301000U;
	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 5U);
	ExpectSent("ARP request for X after its lifetime", link, 4, TcpIpInterfaceVectors::arpRequestForX);
	VHAL_CHECK_EQ(host.SendIpv4(addressZ, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 6U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(5)), 0x0800U);
}


// Test 7: a resolution sends its request at once, and then once a second, and after the third request the waiting packet is dropped one
// second later. The frames are the ARP request of TcpIpInterfaceVectors, each one a second after the one before.
static void PendingPacketIsRetriedOnceASecondAndDroppedAfterThree() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	Host host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	ExpectSent("first ARP request for X", link, 1, TcpIpInterfaceVectors::arpRequestForX);

	simulatedNowMs = 999U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	simulatedNowMs = 1000U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	ExpectSent("second ARP request for X", link, 2, TcpIpInterfaceVectors::arpRequestForX);

	simulatedNowMs = 1999U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 3U);

	simulatedNowMs = 2000U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);
	ExpectSent("third ARP request for X", link, 3, TcpIpInterfaceVectors::arpRequestForX);

	// One second after the third request the packet is dropped: no fourth request goes out.
	simulatedNowMs = 2999U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);

	simulatedNowMs = 3000U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);

	simulatedNowMs = 4000U;
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 4U);

	// The entry is gone, so a new send to X starts a new resolution with its own request at once.
	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 5U);
	ExpectSent("ARP request of a new resolution for X", link, 4, TcpIpInterfaceVectors::arpRequestForX);
}


// Test 8: the pending table has one frame, and while it is taken a second packet is refused with busy, whether it is for the same next hop or
// another one. The refused packets send nothing.
static void FullPendingTableRefusesWithBusy() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	Host host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	const Ipv4Address addressY(192, 168, 1, 51);
	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	VHAL_CHECK_EQ(host.SendIpv4(addressY, protocolIcmp, EchoRequestMessage()), ResultStatus::busy);
	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::busy);
	VHAL_CHECK_EQ(link.SentCount(), 2U);
}


// Test 9: an announcement of an address updates the entry that the peer already has, and adds none. B holds a stale entry for A, which it
// learned from a reply that claims A's address with another MAC; A's gratuitous ARP corrects it. A host C that B has no entry for is
// announced too, and B learns nothing from it.
static void GratuitousArpUpdatesAnExistingEntryOnly() {
	simulatedNowMs = 0U;
	HostPair pair;
	VHAL_CHECK_EQ(pair.b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkB.Inject(TcpIpInterfaceVectors::arpReplyFromOldMac), ResultStatus::ok);
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 1U);

	// A announces its address. Its MAC is the real one, so B's entry for A is updated to it; B does not answer an announcement.
	VHAL_CHECK_EQ(pair.a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	ExpectSent("gratuitous ARP of A", pair.linkA, 0, TcpIpInterfaceVectors::gratuitousA);
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 1U);

	// B sends to A: the entry is live, so the frame goes out at once, to A's real MAC.
	VHAL_CHECK_EQ(pair.b.SendIpv4(addressA, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 2U);
	VHAL_CHECK_EQ(EtherTypeOf(pair.linkB.SentFrame(1)), 0x0800U);
	VHAL_CHECK(DestinationOf(pair.linkB.SentFrame(1)) == macA);

	// C announces 192.168.1.60. B has no entry for it, and the announcement adds none: a send to C needs ARP.
	const Ipv4Address addressC(192, 168, 1, 60);
	VHAL_CHECK_EQ(pair.linkB.Inject(TcpIpInterfaceVectors::gratuitousC), ResultStatus::ok);
	pair.b.Poll();
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 2U);

	VHAL_CHECK_EQ(pair.b.SendIpv4(addressC, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.linkB.SentCount(), 3U);
	VHAL_CHECK_EQ(EtherTypeOf(pair.linkB.SentFrame(2)), 0x0806U);
	const MacAddress broadcast{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
	VHAL_CHECK(DestinationOf(pair.linkB.SentFrame(2)) == broadcast);
}


int main() {
	CacheAgesAndReplacesTheLeastRecentlyUsed();
	PendingPacketIsRetriedOnceASecondAndDroppedAfterThree();
	FullPendingTableRefusesWithBusy();
	GratuitousArpUpdatesAnExistingEntryOnly();
	return VhalCheck::Finish("TestInterfaceArp");
}
