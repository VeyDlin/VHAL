#include "InterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// The hooks that DhcpServer() builds (InterfaceBuilder::DhcpServer) on a simulated wire. A datagram from 0.0.0.0 is taken only on the socket
// that the server marked, and only to the limited broadcast (RFC 1122 section 3.2.1.3 (a), RFC 2131 section 4.1). SendToMac sends one frame to
// the MAC address that it is given, with no ARP and no cache entry. The frames that a test injects are built with the header encoders.
using namespace InterfaceTest;
using TcpIp::UdpDatagram;
using TcpIp::UdpSocket;


namespace TcpIp {


// The friend of the interface that calls the two hooks. The DhcpServer of DhcpServer.h is not part of this test, and Interface.h names the class as
// its friend, so this class takes its place: it has the same template head, and it calls the hooks only.
template <typename ServerInterface, std::size_t Leases>
class DhcpServer {
public:
	static ResultStatus Mark(ServerInterface& networkInterface, UdpSocket socket) {
		return networkInterface.MarkDhcpServer(socket);
	}


	static ResultStatus SendToMac(ServerInterface& networkInterface, UdpSocket socket, const MacAddress& destinationMac, Endpoint to, std::span<const uint8> data) {
		return networkInterface.SendToMac(socket, destinationMac, to, data);
	}
};


}


namespace {


constexpr uint16 portServer = 67;
constexpr uint16 portClient = 68;
constexpr uint16 portNobody = 69;
constexpr MacAddress broadcastMac{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
constexpr Ipv4Address limitedBroadcast(255, 255, 255, 255);


// The builders of the tests, on the simulated clock. Each one is a named function, as in InterfaceTestSupport.h.
inline constexpr auto BuildServerInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2).DhcpServer().Statistics();
}


inline constexpr auto BuildPlainUdpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2).Statistics();
}


using ServerInterfaceType = TcpIp::Interface<&BuildServerInterface>;
using PlainUdpInterfaceType = TcpIp::Interface<&BuildPlainUdpInterface>;
using ServerFriend = TcpIp::DhcpServer<ServerInterfaceType, 4U>;


// Takes the status of an open: the handle when it is ok, and the test has failed when it is not.
UdpSocket Opened(Result<UdpSocket> opened) {
	VHAL_CHECK(opened.IsOk());
	return opened.Value();
}


// Writes an Ethernet frame from the client's MAC address that carries a UDP datagram from sourceAddress to destinationAddress, and returns its
// length. The headers come from their encoders, so the checksum is the codec's. The frame must hold 34 bytes plus the data and the UDP header.
std::size_t BuildFrame(
	std::span<uint8> frame,
	Ipv4Address sourceAddress,
	MacAddress destinationMac,
	Ipv4Address destinationAddress,
	uint16 destinationPort,
	std::span<const uint8> data)
{
	std::span<uint8> udpArea = frame.subspan(34U);
	std::copy(data.begin(), data.end(), udpArea.begin() + 8);

	TcpIp::UdpPacket packet;
	packet.sourcePort = portClient;
	packet.destinationPort = destinationPort;
	Result<std::size_t> udpSize = packet.EncodeHeader(sourceAddress, destinationAddress, udpArea, data.size());
	if (udpSize.IsErr()) {
		return 0U;
	}

	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x3000;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolUdp;
	datagram.source = sourceAddress;
	datagram.destination = destinationAddress;
	Result<std::size_t> header = datagram.EncodeHeader(frame.subspan(14U), udpSize.Value());
	if (header.IsErr()) {
		return 0U;
	}

	std::copy(destinationMac.bytes, destinationMac.bytes + MacAddress::size, frame.begin());
	std::copy(macX.bytes, macX.bytes + MacAddress::size, frame.begin() + 6);
	frame[12] = 0x08U;
	frame[13] = 0x00U;
	return 34U + udpSize.Value();
}


// Injects a datagram from 0.0.0.0 to the limited broadcast on destinationPort, and lets the interface take it.
template <typename HostType>
void InjectUnspecified(SimulatedLink& link, HostType& host, uint16 destinationPort) {
	const std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	std::array<uint8, 128> frame{};
	std::size_t length = BuildFrame(frame, Ipv4Address(), broadcastMac, limitedBroadcast, destinationPort, hello);
	VHAL_CHECK(length > 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), length)), ResultStatus::ok);
	host.Poll();
}


// Gives the server its address, 192.168.1.1 on 255.255.255.0.
template <typename HostType>
void AddressServer(HostType& host) {
	VHAL_CHECK_EQ(host.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
}


}


// A datagram from 0.0.0.0 to the limited broadcast, on the port of the socket that the server marked, is taken: the socket receives its data,
// with the sender's address 0.0.0.0, and no framesBadSource is counted.
static void TestServerSocketTakesTheUnspecifiedSource() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	UdpSocket server = Opened(host.OpenUdp(portServer));
	VHAL_CHECK_EQ(ServerFriend::Mark(host, server), ResultStatus::ok);

	InjectUnspecified(link, host, portServer);

	std::array<uint8, 16> buffer{};
	Result<UdpDatagram> taken = host.ReceiveFrom(server, buffer);
	VHAL_CHECK(taken.IsOk());
	VHAL_CHECK_EQ(taken.Value().size, 5U);
	VHAL_CHECK(taken.Value().from == (Endpoint{ Ipv4Address(), portClient }));
	const std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	VHAL_CHECK(std::equal(hello.begin(), hello.end(), buffer.begin()));
	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 0U);
}


// The same datagram is refused when its socket is not marked, and when no socket holds its port. Both are counted in framesBadSource, and neither
// queues anything. A refused datagram to a closed port gets no Port Unreachable, since it is dropped before the UDP module sees it.
static void TestOtherSocketsDoNot() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	UdpSocket unmarked = Opened(host.OpenUdp(portServer));
	UdpSocket marked = Opened(host.OpenUdp(portClient));
	VHAL_CHECK_EQ(ServerFriend::Mark(host, marked), ResultStatus::ok);
	std::size_t sentBefore = link.SentCount();

	InjectUnspecified(link, host, portServer);
	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 1U);
	std::array<uint8, 16> buffer{};
	VHAL_CHECK_EQ(host.ReceiveFrom(unmarked, buffer).Error(), ResultStatus::timeout);

	InjectUnspecified(link, host, portNobody);
	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 2U);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);
	VHAL_CHECK_EQ(host.ReceiveFrom(marked, buffer).Error(), ResultStatus::timeout);
}


// A datagram from 0.0.0.0 to the server's own address is refused, even on the marked socket: the exception is for the limited broadcast only.
static void TestUnspecifiedSourceToOurAddressIsDropped() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	UdpSocket server = Opened(host.OpenUdp(portServer));
	VHAL_CHECK_EQ(ServerFriend::Mark(host, server), ResultStatus::ok);

	const std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	std::array<uint8, 128> frame{};
	std::size_t length = BuildFrame(frame, Ipv4Address(), macB, addressB, portServer, hello);
	VHAL_CHECK(length > 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), length)), ResultStatus::ok);
	host.Poll();

	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 1U);
	std::array<uint8, 16> buffer{};
	VHAL_CHECK_EQ(host.ReceiveFrom(server, buffer).Error(), ResultStatus::timeout);
}


// SendToMac sends the datagram at once, to the MAC address it is given, with the server's address as the source. The frame is checked byte for
// byte: the header's identification is 1, the first datagram of the interface, and the IPv4 checksum 0xB747 and the UDP checksum 0x37F7 are
// worked out by hand. A later SendTo to the same address starts an ARP request, which shows that SendToMac left the cache without an entry.
static void TestSendToMac() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	UdpSocket server = Opened(host.OpenUdp(portServer));
	VHAL_CHECK_EQ(ServerFriend::Mark(host, server), ResultStatus::ok);

	// The IPv4 header: 45 00 00 21 00 01 40 00 40 11, the checksum B7 47, then 192.168.1.1 and 192.168.1.50. The UDP header: 67, 68, length 13 and
	// the checksum 37 F7. The data is "hello".
	const std::array<uint8, 47> expected = {
		0x02, 0x00, 0x00, 0x00, 0x00, 0x32,
		0x02, 0x00, 0x00, 0x00, 0x00, 0x0B,
		0x08, 0x00,
		0x45, 0x00, 0x00, 0x21, 0x00, 0x01, 0x40, 0x00, 0x40, 0x11, 0xB7, 0x47, 0xC0, 0xA8, 0x01, 0x01, 0xC0, 0xA8, 0x01, 0x32,
		0x00, 0x43, 0x00, 0x44, 0x00, 0x0D, 0x37, 0xF7,
		0x68, 0x65, 0x6C, 0x6C, 0x6F
	};
	const std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	std::size_t before = link.SentCount();
	VHAL_CHECK_EQ(ServerFriend::SendToMac(host, server, macX, Endpoint{ addressX, portClient }, hello), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);
	std::span<const uint8> frame = link.SentFrame(before);
	VHAL_CHECK(frame.size() >= expected.size());
	VHAL_CHECK(SameBytes(frame.first(expected.size()), expected));

	// The cache holds no entry for addressX: a SendTo to it starts an ARP request, not a frame to macX.
	VHAL_CHECK_EQ(host.SendTo(server, Endpoint{ addressX, portClient }, hello), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), before + 2U);
	VHAL_CHECK_EQ(EtherTypeOf(link.SentFrame(before + 1U)), 0x0806U);
}


// An interface built without DhcpServer() has none of the hooks: the flag is false, and the datagram from 0.0.0.0 to a socket on its port is
// refused, as it was before the option existed.
static void TestWithoutTheOption() {
	simulatedNowMs = 0U;
	VHAL_CHECK(!PlainUdpInterfaceType::dhcpServerEnabled);
	VHAL_CHECK(ServerInterfaceType::dhcpServerEnabled);

	SimulatedLink link(macB);
	PlainUdpInterfaceType host(link);
	AddressServer(host);
	UdpSocket server = Opened(host.OpenUdp(portServer));

	const std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	std::array<uint8, 128> frame{};
	std::size_t length = BuildFrame(frame, Ipv4Address(), broadcastMac, limitedBroadcast, portServer, hello);
	VHAL_CHECK(length > 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), length)), ResultStatus::ok);
	host.Poll();

	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 1U);
	std::array<uint8, 16> buffer{};
	VHAL_CHECK_EQ(host.ReceiveFrom(server, buffer).Error(), ResultStatus::timeout);
}


int main() {
	TestServerSocketTakesTheUnspecifiedSource();
	TestOtherSocketsDoNot();
	TestUnspecifiedSourceToOurAddressIsDropped();
	TestSendToMac();
	TestWithoutTheOption();
	return VhalCheck::Finish("TestInterfaceDhcpServer");
}
