#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>


// The refusals of ConnectTcp, each one checked in its order: the parameters first (RFC 9293 section 3.9.1 and RFC 1122 section 4.2.3.10
// for the addresses that no connection may use), then the address and the route of this interface, then the port that the caller gave,
// then the free slot, and at last the ephemeral port. A refused open changes nothing that the peer can see.
using namespace InterfaceTest;


static ResultStatus StatusOfConnect(TcpInterfaceTwo& host, Endpoint to, const TcpIp::TcpSocketSettings& settings) {
	Result<TcpIp::TcpSocket> result = host.ConnectTcp(to, settings);
	return result.IsErr() ? result.Error() : ResultStatus::ok;
}


// The parameters are refused before the address: with no address set, a zero port or a bad address is still invalidParameter.
static void ParametersAreCheckedFirst() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceTwo host(link);
	const TcpIp::TcpSocketSettings settings;
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressB, 0U }, settings), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ Ipv4Address(255, 255, 255, 255), peerPort }, settings), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ Ipv4Address(224, 0, 0, 1), peerPort }, settings), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ Ipv4Address(0, 0, 0, 0), peerPort }, settings), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ Ipv4Address(127, 0, 0, 1), peerPort }, settings), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ Ipv4Address(240, 0, 0, 1), peerPort }, settings), ResultStatus::invalidParameter);

	TcpIp::TcpSocketSettings noTimeout;
	noTimeout.connectTimeoutMs = 0U;
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressB, peerPort }, noTimeout), ResultStatus::invalidParameter);

	// The timers take at most 0x7FFFFFFF ms (Ticks::Elapsed needs a poll before the counter wraps): a longer connect timeout or keep-alive is
	// refused, and the largest one is taken as it is.
	TcpIp::TcpSocketSettings tooLongTimeout;
	tooLongTimeout.connectTimeoutMs = 0x80000000U;
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressB, peerPort }, tooLongTimeout), ResultStatus::invalidParameter);
	TcpIp::TcpSocketSettings tooLongKeepAlive;
	tooLongKeepAlive.keepAliveMs = 0x80000000U;
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressB, peerPort }, tooLongKeepAlive), ResultStatus::invalidParameter);
	TcpIp::TcpSocketSettings largest;
	largest.connectTimeoutMs = 0x7FFFFFFFU;
	largest.keepAliveMs = 0x7FFFFFFFU;
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressB, peerPort }, largest), ResultStatus::notReady);

	// Without an address of our own: notReady, for a valid destination.
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressB, peerPort }, settings), ResultStatus::notReady);
	VHAL_CHECK_EQ(link.SentCount(), 0U);
}


// Our own address is refused, and so is a destination that no route reaches while there is no gateway (RFC 1122 section 3.3.1).
static void AddressAndRouteAreChecked() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceTwo host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	const TcpIp::TcpSocketSettings settings;
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressA, peerPort }, settings), ResultStatus::invalidParameter);
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ Ipv4Address(10, 0, 0, 1), peerPort }, settings), ResultStatus::networkIsUnreachable);
	VHAL_CHECK_EQ(link.SentCount(), 1U);
}


// A port that the caller gives is in use when a busy slot holds it with the same remote end (RFC 9293 section 3.9.1 and RFC 6056). The same port
// to another remote end is free. A port in use is refused before a full table is, since it is checked first.
static void GivenPortAndBusyTable() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	TcpInterfaceTwo host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpSocketSettings given;
	given.localPort = 5000U;
	Result<TcpIp::TcpSocket> first = host.ConnectTcp(Endpoint{ addressB, peerPort }, given);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(host.StatusOf(first.Value()).Value().localPort, 5000U);

	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressB, peerPort }, given), ResultStatus::addressAlreadyInUse);

	Result<TcpIp::TcpSocket> second = host.ConnectTcp(Endpoint{ addressX, peerPort }, given);
	VHAL_CHECK(second.IsOk());

	// Both slots are busy: a new open is refused with busy, and a port in use with the same remote end still says addressAlreadyInUse.
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ Ipv4Address(192, 168, 1, 60), peerPort }, TcpIp::TcpSocketSettings{}), ResultStatus::busy);
	VHAL_CHECK_EQ(StatusOfConnect(host, Endpoint{ addressB, peerPort }, given), ResultStatus::addressAlreadyInUse);
}


// A link whose MTU the test sets, so the connect check sees the values at the floor of the range.
class MtuLink : public SimulatedLink {
public:
	explicit MtuLink(MacAddress address, uint16 given) : SimulatedLink(address), mtu(given) {
	}


	uint16 GetMtu() const override {
		return mtu;
	}


private:
	uint16 mtu;
};


// A connection needs a segment of at least 64 bytes, so the link's MTU must leave 40 bytes of headers and 64 of data: 40 and below are refused
// with messageTooLong, and 104 is the least that is taken. The result is read at each value, so a subtraction that wraps shows. A jumbo link
// of 9000 bytes is taken.
static void MtuThatLeavesNoSegmentIsRefused() {
	simulatedNowMs = 1000U;
	const std::array<uint16, 4U> mtus{ 0U, 39U, 40U, 103U };
	for (uint16 mtu : mtus) {
		MtuLink link(macA, mtu);
		TcpInterfaceOne host(link);
		VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		Result<TcpIp::TcpSocket> opened = host.ConnectTcp(Endpoint{ addressB, peerPort });
		VHAL_CHECK(opened.IsErr());
		VHAL_CHECK_EQ(opened.Error(), ResultStatus::messageTooLong);
	}

	MtuLink link(macA, 104U);
	TcpInterfaceOne host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(host.ConnectTcp(Endpoint{ addressB, peerPort }).IsOk());

	MtuLink jumbo(macA, 9000U);
	TcpInterfaceOne jumboHost(jumbo);
	VHAL_CHECK_EQ(jumboHost.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK(jumboHost.ConnectTcp(Endpoint{ addressB, peerPort }).IsOk());
}


int main() {
	MtuThatLeavesNoSegmentIsRefused();
	ParametersAreCheckedFirst();
	AddressAndRouteAreChecked();
	GivenPortAndBusyTable();
	return VhalCheck::Finish("TestInterfaceTcpRefusals");
}
