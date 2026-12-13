#include "InterfaceTestSupport.h"
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The addressing of the interface: with no address set it sends nothing and learns nothing, ClearAddress silences it and drops its state,
// and SetAddress refuses the values it cannot use. The address is set at run time, as DHCP will set it.
using namespace InterfaceTest;


// Test 14: with no address the interface refuses to send, and it does not learn from an ARP packet, since none is for us. The ARP request
// for A gets no reply. Once an address is set, a send to B needs ARP, which shows that nothing was learned.
static void WithoutAnAddressNothingIsSentOrLearned() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	Host host(link);
	VHAL_CHECK(!host.HasAddress());

	VHAL_CHECK_EQ(host.SendIpv4(addressB, protocolIcmp, EchoRequestMessage()), ResultStatus::notReady);
	VHAL_CHECK_EQ(host.SendIpv4(Ipv4Address(255, 255, 255, 255), protocolIcmp, EchoRequestMessage()), ResultStatus::notReady);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::arpRequestForA), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::arpReplyFromB), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 0U);

	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(host.SendIpv4(addressB, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	ExpectSent("gratuitous ARP of A once it has an address", link, 0, TcpIpInterfaceVectors::gratuitousA);
	ExpectSent("ARP request for B, since nothing was learned", link, 1, TcpIpInterfaceVectors::arpRequestForB);
}


// Test 15: ClearAddress removes the address, the ARP cache and the waiting packets. Afterwards nothing is sent, an ARP request for the old address
// gets no reply, and the waiting resolution sends no more requests. A new address starts with an empty cache, so a send to B needs ARP again.
static void ClearAddressSilencesTheInterfaceAndDropsItsState() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	Host host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::arpReplyFromB), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	VHAL_CHECK_EQ(host.SendIpv4(addressX, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	host.ClearAddress();
	VHAL_CHECK(!host.HasAddress());
	VHAL_CHECK(host.GetAddress().IsZero());
	VHAL_CHECK_EQ(host.SendIpv4(addressB, protocolIcmp, EchoRequestMessage()), ResultStatus::notReady);

	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::arpRequestForA), ResultStatus::ok);
	simulatedNowMs = 5000U;
	host.Poll();
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
	VHAL_CHECK_EQ(link.SentCount(), 2U);

	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(host.SendIpv4(addressB, protocolIcmp, EchoRequestMessage()), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 4U);
	ExpectSent("gratuitous ARP after the new SetAddress", link, 2, TcpIpInterfaceVectors::gratuitousA);
	ExpectSent("ARP request for B after ClearAddress emptied the cache", link, 3, TcpIpInterfaceVectors::arpRequestForB);
}


// Test 16: SetAddress refuses an address that is zero or the limited broadcast, a netmask that is not a run of ones, and a gateway outside
// the subnet. A refused call changes nothing and sends nothing. A link that is down keeps the address and returns the status of the
// announcement, which did not go out.
static void SetAddressRefusesValuesItCannotUse() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	Host host(link);

	VHAL_CHECK_EQ(host.SetAddress(noAddress, netmask24, noAddress), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(host.SetAddress(Ipv4Address(255, 255, 255, 255), netmask24, noAddress), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(host.SetAddress(addressA, Ipv4Address(255, 0, 255, 0), noAddress), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, Ipv4Address(10, 0, 0, 1)), ResultStatus::invalidParameter);
	VHAL_CHECK(!host.HasAddress());
	VHAL_CHECK_EQ(link.SentCount(), 0U);

	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, addressB), ResultStatus::ok);
	VHAL_CHECK(host.HasAddress());
	VHAL_CHECK(host.GetAddress() == addressA);
	VHAL_CHECK(host.GetNetmask() == netmask24);
	VHAL_CHECK(host.GetGateway() == addressB);
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	link.SetUp(false);
	VHAL_CHECK_EQ(host.SetAddress(Ipv4Address(192, 168, 1, 11), netmask24, noAddress), ResultStatus::notReady);
	VHAL_CHECK(host.GetAddress() == Ipv4Address(192, 168, 1, 11));
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


int main() {
	WithoutAnAddressNothingIsSentOrLearned();
	ClearAddressSilencesTheInterfaceAndDropsItsState();
	SetAddressRefusesValuesItCannotUse();
	return VhalCheck::Finish("TestInterfaceAddress");
}
