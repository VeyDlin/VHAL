#include "InterfaceTestSupport.h"
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>


// The ARP senders that the interface refuses before it learns or answers (RFC 826, RFC 5227 sections 2.1.1 and 2.4). A refused packet is
// dropped and counted, and it is not learned, and it gets no reply. Each drop is checked three ways: nothing is sent when it is taken, the
// counter that names it counts one, and the cache does not hold the sender, which the next send to a probe address shows: it starts an ARP
// request instead of going straight out to a learned MAC address. A valid request is still answered, and learned.
using namespace InterfaceTest;


namespace {


// The builder with Statistics() chosen, on the simulated clock, so that the counters of the drops can be read.
inline constexpr auto BuildArpSenderInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Statistics();
}


using ArpSenderInterfaceType = TcpIp::Interface<&BuildArpSenderInterface>;


// The interface with SendIpv4 made public, so that a test can send to the probe address the way a protocol module does.
class ArpSenderHost : public ArpSenderInterfaceType {
public:
	using ArpSenderInterfaceType::ArpSenderInterfaceType;
	using ArpSenderInterfaceType::SendIpv4;
};


constexpr MacAddress macBroadcast{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
constexpr MacAddress macGroup{ { 0x01, 0x00, 0x5E, 0x00, 0x00, 0x01 } };
constexpr Ipv4Address limitedBroadcast(255, 255, 255, 255);
constexpr Ipv4Address directedBroadcast(192, 168, 1, 255);
constexpr Ipv4Address multicastGroup(224, 0, 0, 1);
constexpr Ipv4Address classE(240, 0, 0, 1);
constexpr Ipv4Address loopback(127, 0, 0, 1);
constexpr Ipv4Address zeroAddress{};


// An ARP request from sender for targetAddress, as a 60-byte frame: broadcast to the Ethernet destination, the operation 1, and a zero target
// MAC address (RFC 826). The Ethernet source is the sender's MAC, as ArpReplyFrame sets it.
std::array<uint8, 60> ArpRequestFrame(MacAddress sender, Ipv4Address senderAddress, Ipv4Address targetAddress) {
	std::array<uint8, 60> frame = ArpReplyFrame(sender, senderAddress, macBroadcast, targetAddress);
	frame[21] = 0x01U;
	std::fill(frame.begin() + 32, frame.begin() + 38, uint8{ 0U });
	return frame;
}


// Injects a refused ARP request from sender and checks the drop: no frame is sent, the counter counts one drop, and the cache does not hold the
// sender, as the send to probeAddress shows: a learned entry would send at once, and an unlearned one starts an ARP request. probeAddress is the
// sender's own address where that address is on our subnet, and X otherwise.
void ExpectArpDropped(
	const char* label,
	MacAddress sender,
	Ipv4Address senderAddress,
	Ipv4Address probeAddress,
	uint32 TcpIp::InterfaceStatistics::* counter)
{
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	ArpSenderHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	std::size_t sentBefore = link.SentCount();

	VHAL_CHECK_EQ(link.Inject(ArpRequestFrame(sender, senderAddress, addressA)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);
	VHAL_CHECK_EQ(host.GetStatistics().*counter, 1U);

	VHAL_CHECK_EQ(host.SendIpv4(probeAddress, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore + 1U);
	bool arpRequest = EtherTypeOf(link.SentFrame(sentBefore)) == 0x0806U;
	VhalCheck::ExpectTrue(arpRequest, __FILE__, __LINE__, label);
}


}


// A sender MAC that is the broadcast address is refused. The broadcast address has the group bit set, so the check is the group bit.
static void BroadcastSenderMacIsDropped() {
	ExpectArpDropped("broadcast sender MAC", macBroadcast, addressX, addressX, &TcpIp::InterfaceStatistics::arpBadSender);
}


// A sender MAC that is a group address is refused.
static void GroupSenderMacIsDropped() {
	ExpectArpDropped("group sender MAC", macGroup, addressX, addressX, &TcpIp::InterfaceStatistics::arpBadSender);
}


// The sender addresses that no sender may claim (RFC 1122 section 3.2.1.3): the limited broadcast, the directed broadcast of our subnet,
// multicast, class E and loopback. Each one is refused with the same check as a datagram's source. Those addresses are not unicast, or not on
// our subnet, so a send to them never reaches the cache: the probe is X, and the check of the cache is that X is still unlearned.
static void BadSenderAddressesAreDropped() {
	ExpectArpDropped("limited broadcast sender", macX, limitedBroadcast, addressX, &TcpIp::InterfaceStatistics::arpBadSender);
	ExpectArpDropped("directed broadcast sender", macX, directedBroadcast, addressX, &TcpIp::InterfaceStatistics::arpBadSender);
	ExpectArpDropped("multicast sender", macX, multicastGroup, addressX, &TcpIp::InterfaceStatistics::arpBadSender);
	ExpectArpDropped("class E sender", macX, classE, addressX, &TcpIp::InterfaceStatistics::arpBadSender);
	ExpectArpDropped("loopback sender", macX, loopback, addressX, &TcpIp::InterfaceStatistics::arpBadSender);
}


// Another host that claims our address is an address conflict: it is not learned, and it is not answered, even though it is a request for us.
// The probe is our own address, which is on the subnet: a learned entry would send to the claimant's MAC at once.
static void ConflictingSenderIsNotAnswered() {
	ExpectArpDropped("sender claims our address", macX, addressA, addressA, &TcpIp::InterfaceStatistics::arpAddressConflicts);
}


// A sender address of 0.0.0.0 is an ARP probe (RFC 5227 section 2.1.1). It is not learned and not answered here, and it is not counted as a
// bad sender: the probe is a normal packet of the duplicate address test, which the RFC 5227 module of a later stage answers.
static void ProbeIsNeitherAnsweredNorCounted() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	ArpSenderHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	std::size_t sentBefore = link.SentCount();

	VHAL_CHECK_EQ(link.Inject(ArpRequestFrame(macX, zeroAddress, addressA)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);
	VHAL_CHECK_EQ(host.GetStatistics().arpBadSender, 0U);
	VHAL_CHECK_EQ(host.GetStatistics().arpAddressConflicts, 0U);
}


// A valid request from X for our address is answered to X's MAC, and X is learned: a send to X then goes straight out to its MAC, with no ARP.
static void ValidRequestIsStillAnsweredAndLearned() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	ArpSenderHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	std::size_t sentBefore = link.SentCount();

	VHAL_CHECK_EQ(link.Inject(ArpRequestFrame(macX, addressX, addressA)), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), sentBefore + 1U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(sentBefore)), 0x0806U);
	VHAL_CHECK(DestinationOf(link.SentFrame(sentBefore)) == macX);
	VHAL_CHECK(link.SentFrame(sentBefore)[21] == 0x02U);
	VHAL_CHECK_EQ(host.GetStatistics().arpBadSender, 0U);

	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore + 2U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(sentBefore + 1U)), 0x0800U);
	VHAL_CHECK(DestinationOf(link.SentFrame(sentBefore + 1U)) == macX);
}


// The sender MAC of an ARP packet is not required to match the Ethernet source (proxy ARP and bridges may differ). Here the frame's source is B,
// and the packet's sender is X with MAC X: the reply goes to the sender's MAC, X, and X is learned.
static void SenderMacNeedNotMatchEthernetSource() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	ArpSenderHost host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	std::size_t sentBefore = link.SentCount();

	std::array<uint8, 60> frame = ArpRequestFrame(macX, addressX, addressA);
	std::copy(macB.bytes, macB.bytes + MacAddress::size, frame.begin() + 6);
	VHAL_CHECK_EQ(link.Inject(frame), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), sentBefore + 1U);
	VHAL_CHECK(DestinationOf(link.SentFrame(sentBefore)) == macX);
	VHAL_CHECK_EQ(host.GetStatistics().arpBadSender, 0U);

	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(sentBefore + 1U)), 0x0800U);
	VHAL_CHECK(DestinationOf(link.SentFrame(sentBefore + 1U)) == macX);
}


int main() {
	BroadcastSenderMacIsDropped();
	GroupSenderMacIsDropped();
	BadSenderAddressesAreDropped();
	ConflictingSenderIsNotAnswered();
	ProbeIsNeitherAnsweredNorCounted();
	ValidRequestIsStillAnsweredAndLearned();
	SenderMacNeedNotMatchEthernetSource();
	return VhalCheck::Finish("TestInterfaceArpSender");
}
