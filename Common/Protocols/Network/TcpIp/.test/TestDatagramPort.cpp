#include "InterfaceTestSupport.h"
#include <Adapter/DatagramAdapter.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/DatagramPort.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The DatagramAdapter port over the UDP sockets of the interface. The contract is kept end to end between two interfaces, the receive does not
// wait in the non-blocking mode, the timeout is read on the interface's clock, and the statuses after SetParameters() and Close() are those of the
// contract. The port does not sleep: a timeout test uses a clock that moves on each read, so that its loop ends.
using namespace InterfaceTest;


namespace {


// The clock of the timeout test. It moves one millisecond each time it is read, so a receive loop with a timeout ends.
uint32 TickingNowMs() {
	simulatedNowMs = simulatedNowMs + 1U;
	return simulatedNowMs;
}


inline constexpr auto BuildPortInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(4);
}


inline constexpr auto BuildTickingPortInterface() {
	return TcpIp::InterfaceBuilder().Clock<&TickingNowMs>().Udp(4);
}


using PortInterfaceType = TcpIp::Interface<&BuildPortInterface>;
using TickingInterfaceType = TcpIp::Interface<&BuildTickingPortInterface>;


constexpr std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };


DatagramAdapter::Parameters ParametersOf(uint16 localPort) {
	DatagramAdapter::Parameters parameters;
	parameters.localPort = localPort;
	return parameters;
}


}


// Two ports on two interfaces, A at 5000 and B at 9000. A sends "hello" to B. B's first receive is non-blocking and returns timeout, since the ARP
// exchange is not complete; A's receive takes the ARP reply and sends the datagram; B's next receive takes it, with A's endpoint.
static void ContractHoldsEndToEndBetweenTwoInterfaces() {
	simulatedNowMs = 0U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	SimulatedLink::Connect(linkA, linkB);
	linkA.SetUp(true);
	linkB.SetUp(true);
	PortInterfaceType stackA(linkA);
	PortInterfaceType stackB(linkB);
	VHAL_CHECK_EQ(stackA.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(stackB.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	CooperativeRunner<PortInterfaceType> runnerA(stackA);
	CooperativeRunner<PortInterfaceType> runnerB(stackB);
	DatagramPort<CooperativeRunner<PortInterfaceType>> portA(runnerA);
	DatagramPort<CooperativeRunner<PortInterfaceType>> portB(runnerB);
	VHAL_CHECK_EQ(portA.SetParameters(ParametersOf(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(portB.SetParameters(ParametersOf(9000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(portA.GetLocalPort().Value(), 5000U);
	// The clock of this test does not move, so a receive with the default timeout would never end: each receive polls once.
	portA.SetIoTimeout(0U);
	portB.SetIoTimeout(0U);

	VHAL_CHECK_EQ(portA.SendTo(Endpoint{ addressB, 9000U }, hello), ResultStatus::ok);

	std::array<uint8, 16> buffer{};
	VHAL_CHECK_EQ(portB.ReceiveFrom(buffer).Error(), ResultStatus::timeout);
	VHAL_CHECK_EQ(portA.ReceiveFrom(buffer).Error(), ResultStatus::timeout);

	Result<DatagramAdapter::Datagram> received = portB.ReceiveFrom(buffer);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK_EQ(received.Value().size, 5U);
	VHAL_CHECK(!received.Value().truncated);
	VHAL_CHECK(received.Value().from == (Endpoint{ addressA, 5000U }));
	VHAL_CHECK(std::equal(hello.begin(), hello.end(), buffer.begin()));
}


// With an I/O timeout of 0 a receive polls once and returns timeout at once, when nothing is queued: the clock does not move.
static void NonBlockingReceiveReturnsTimeoutAtOnce() {
	simulatedNowMs = 100U;
	SimulatedLink link(macA);
	PortInterfaceType stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	CooperativeRunner<PortInterfaceType> runner(stack);
	DatagramPort<CooperativeRunner<PortInterfaceType>> port(runner);
	VHAL_CHECK_EQ(port.SetParameters(ParametersOf(5000U)), ResultStatus::ok);
	port.SetIoTimeout(0U);

	std::array<uint8, 8> buffer{};
	VHAL_CHECK_EQ(port.ReceiveFrom(buffer).Error(), ResultStatus::timeout);
	VHAL_CHECK_EQ(simulatedNowMs, 100U);
}


// With an I/O timeout of 50 ms a receive keeps polling until 50 ms have passed on the interface's clock, and then it returns timeout.
static void ReceiveTimesOutOnTheInterfaceClock() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	TickingInterfaceType stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	CooperativeRunner<TickingInterfaceType> runner(stack);
	DatagramPort<CooperativeRunner<TickingInterfaceType>> port(runner);
	VHAL_CHECK_EQ(port.SetParameters(ParametersOf(5000U)), ResultStatus::ok);
	port.SetIoTimeout(50U);

	uint32 start = simulatedNowMs;
	std::array<uint8, 8> buffer{};
	VHAL_CHECK_EQ(port.ReceiveFrom(buffer).Error(), ResultStatus::timeout);
	VHAL_CHECK(simulatedNowMs - start >= 50U);
}


// Before SetParameters() the port has no socket, and its operations return noInit. After Close() they return noConnection, and Close() of a closed
// port is ok. SetParameters() opens the socket again, on the port it is given.
static void StatusesFollowTheContractAroundCloseAndReopen() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	PortInterfaceType stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	CooperativeRunner<PortInterfaceType> runner(stack);
	DatagramPort<CooperativeRunner<PortInterfaceType>> port(runner);
	port.SetIoTimeout(0U);

	std::array<uint8, 8> buffer{};
	VHAL_CHECK_EQ(port.SendTo(Endpoint{ addressB, 9000U }, hello), ResultStatus::noInit);
	VHAL_CHECK_EQ(port.ReceiveFrom(buffer).Error(), ResultStatus::noInit);

	VHAL_CHECK_EQ(port.SetParameters(ParametersOf(0U)), ResultStatus::ok);
	Result<uint16> ephemeral = port.GetLocalPort();
	VHAL_CHECK(ephemeral.IsOk());
	VHAL_CHECK(ephemeral.Value() >= 49152U);
	VHAL_CHECK_EQ(port.SendTo(Endpoint{ addressB, 9000U }, hello), ResultStatus::ok);

	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(port.SendTo(Endpoint{ addressB, 9000U }, hello), ResultStatus::noConnection);
	VHAL_CHECK_EQ(port.ReceiveFrom(buffer).Error(), ResultStatus::noConnection);
	VHAL_CHECK_EQ(port.GetLocalPort().Error(), ResultStatus::noConnection);
	VHAL_CHECK_EQ(port.JoinMulticast(Ipv4Address(224, 0, 0, 251)), ResultStatus::noConnection);

	VHAL_CHECK_EQ(port.SetParameters(ParametersOf(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(port.GetLocalPort().Value(), 5000U);
	// The send before Close() is still waiting for ARP in the single pending slot, so a send now would be busy. A receive shows the socket is open.
	VHAL_CHECK_EQ(port.ReceiveFrom(buffer).Error(), ResultStatus::timeout);
}


// The port of an interface without MulticastGroups() says notSupported for a join, as the contract allows for a stack that has no multicast.
static void JoinIsNotSupportedWithoutMulticastGroups() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	PortInterfaceType stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	CooperativeRunner<PortInterfaceType> runner(stack);
	DatagramPort<CooperativeRunner<PortInterfaceType>> port(runner);
	VHAL_CHECK_EQ(port.SetParameters(ParametersOf(5000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(port.JoinMulticast(Ipv4Address(224, 0, 0, 251)), ResultStatus::notSupported);
}


int main() {
	ContractHoldsEndToEndBetweenTwoInterfaces();
	NonBlockingReceiveReturnsTimeoutAtOnce();
	ReceiveTimesOutOnTheInterfaceClock();
	StatusesFollowTheContractAroundCloseAndReopen();
	JoinIsNotSupportedWithoutMulticastGroups();
	return VhalCheck::Finish("TestDatagramPort");
}
