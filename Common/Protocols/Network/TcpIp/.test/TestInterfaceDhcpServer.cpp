#include "InterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Protocols/Network/TcpIp/DhcpServer.h>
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


// The DHCP server's use of the interface, on a simulated wire. A datagram from 0.0.0.0 is taken only on the socket that the server marked, and only to
// the limited broadcast (RFC 1122 section 3.2.1.3 (a), RFC 2131 section 4.1). The socket is marked by DhcpServer::Start, which is the only caller of the
// interface's server hooks, and a reply to a client with no address is sent to its hardware address with no ARP. The frames that a test injects are
// built with the header encoders.
using namespace InterfaceTest;
using TcpIp::UdpDatagram;
using TcpIp::UdpSocket;


namespace {


constexpr uint16 portServer = 67;
constexpr uint16 portClient = 68;
constexpr uint16 portNobody = 69;
constexpr MacAddress broadcastMac{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
constexpr Ipv4Address limitedBroadcast(255, 255, 255, 255);
constexpr Ipv4Address poolFirst(192, 168, 1, 100);


// The builders of the tests, on the simulated clock. Each one is a named function, as in InterfaceTestSupport.h.
inline constexpr auto BuildServerInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2).DhcpServer().Statistics();
}


inline constexpr auto BuildPlainUdpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2).Statistics();
}


using ServerInterfaceType = TcpIp::Interface<&BuildServerInterface>;
using PlainUdpInterfaceType = TcpIp::Interface<&BuildPlainUdpInterface>;
using ServerType = TcpIp::DhcpServer<ServerInterfaceType, 1U>;


// Takes the status of an open: the handle when it is ok, and the test has failed when it is not.
UdpSocket Opened(Result<UdpSocket> opened) {
	VHAL_CHECK(opened.IsOk());
	return opened.Value();
}


// Writes an Ethernet frame from the client's MAC address that carries a UDP datagram from sourceAddress to destinationAddress, and returns its
// length. The headers come from their encoders, so the checksum is the codec's. The frame must hold 34 bytes plus the data and the UDP header. A
// datagram with moreFragments set is a fragment (RFC 791 section 3.2).
std::size_t BuildFrame(
	std::span<uint8> frame,
	Ipv4Address sourceAddress,
	MacAddress destinationMac,
	Ipv4Address destinationAddress,
	uint16 destinationPort,
	std::span<const uint8> data,
	bool moreFragments = false)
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
	datagram.moreFragments = moreFragments;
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


// The settings of the server in these tests: a pool of one address, 192.168.1.100.
TcpIp::DhcpServerSettings PoolSettings() {
	TcpIp::DhcpServerSettings settings;
	settings.firstAddress = poolFirst;
	return settings;
}


// Writes a DISCOVER of mac, from the client with no address and with the broadcast flag clear, so that the server answers to the hardware address.
// Returns the length of the message.
std::size_t BuildDiscover(std::span<uint8> message, MacAddress mac) {
	TcpIp::DhcpMessage header;
	header.operation = TcpIp::DhcpMessage::operationRequest;
	header.clientHardwareAddress = mac;
	VHAL_CHECK(header.EncodeHeader(message).IsOk());
	TcpIp::DhcpOptionWriter writer(message, TcpIp::DhcpMessage::optionsOffset);
	writer.AddByte(TcpIp::DhcpOptionCode::messageType, TcpIp::DhcpMessageType::discover);
	Result<std::size_t> length = writer.Finish();
	VHAL_CHECK(length.IsOk());
	return length.Value();
}


// The IPv4 destination of a frame that carries IPv4 with no options: bytes 30 to 33.
Ipv4Address IpDestinationOfFrame(std::span<const uint8> frame) {
	return Ipv4Address(frame[30], frame[31], frame[32], frame[33]);
}


// The UDP source port of a frame with an IPv4 header of 20 bytes: bytes 34 and 35.
uint16 UdpSourcePortOfFrame(std::span<const uint8> frame) {
	return static_cast<uint16>((static_cast<uint16>(frame[34]) << 8U) | static_cast<uint16>(frame[35]));
}


// The UDP destination port of the same frame: bytes 36 and 37.
uint16 UdpDestinationPortOfFrame(std::span<const uint8> frame) {
	return static_cast<uint16>((static_cast<uint16>(frame[36]) << 8U) | static_cast<uint16>(frame[37]));
}


}


// A datagram from 0.0.0.0 to the limited broadcast, on the port of the socket that the server marked, is taken: the server takes its message, and no
// framesBadSource is counted.
static void TestServerSocketTakesTheUnspecifiedSource() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	ServerType server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	InjectUnspecified(link, host, portServer);
	server.Poll();

	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 0U);
	VHAL_CHECK_EQ(server.GetStatistics().messagesMalformed, 1U);
}


// The same datagram is refused when its socket is not marked, and when no socket holds its port. Both are counted in framesBadSource, and neither
// queues anything or sends anything. A refused datagram to a closed port gets no Port Unreachable, since it is dropped before the UDP module sees it.
static void TestOtherSocketsDoNot() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	UdpSocket unmarked = Opened(host.OpenUdp(portServer));
	UdpSocket other = Opened(host.OpenUdp(portClient));
	std::size_t sentBefore = link.SentCount();
	std::array<uint8, 16> buffer{};

	InjectUnspecified(link, host, portServer);
	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 1U);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);
	VHAL_CHECK_EQ(host.ReceiveFrom(unmarked, buffer).Error(), ResultStatus::timeout);

	InjectUnspecified(link, host, portClient);
	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 2U);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);
	VHAL_CHECK_EQ(host.ReceiveFrom(other, buffer).Error(), ResultStatus::timeout);

	InjectUnspecified(link, host, portNobody);
	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 3U);
	VHAL_CHECK_EQ(link.SentCount(), sentBefore);
}


// A datagram from 0.0.0.0 to the server's own address is refused, even on the marked socket: the exception is for the limited broadcast only.
static void TestUnspecifiedSourceToOurAddressIsDropped() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	ServerType server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	const std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	std::array<uint8, 128> frame{};
	std::size_t length = BuildFrame(frame, Ipv4Address(), macB, addressB, portServer, hello);
	VHAL_CHECK(length > 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), length)), ResultStatus::ok);
	host.Poll();
	server.Poll();

	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 1U);
	VHAL_CHECK_EQ(server.GetStatistics().messagesMalformed, 0U);
}


// A fragment from 0.0.0.0 to the limited broadcast on the marked socket's port is refused as a bad source, not as a fragment: it has no UDP header
// for the port to be read from, so the server's socket does not take it.
static void TestUnspecifiedFragmentIsBadSource() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	ServerType server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	const std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	std::array<uint8, 128> frame{};
	std::size_t length = BuildFrame(frame, Ipv4Address(), broadcastMac, limitedBroadcast, portServer, hello, true);
	VHAL_CHECK(length > 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), length)), ResultStatus::ok);
	host.Poll();

	VHAL_CHECK_EQ(host.GetStatistics().framesBadSource, 1U);
	VHAL_CHECK_EQ(host.GetStatistics().framesFragment, 0U);
	server.Poll();
	VHAL_CHECK_EQ(server.GetStatistics().messagesMalformed, 0U);
}


// A reply to a client with no address, with the broadcast flag clear, is sent at once to the client's hardware address and to yiaddr, with the
// server's address as the source, and no ARP request is sent for yiaddr. The check reads the frame's MAC and IPv4 destinations and its UDP ports.
static void TestSendToMac() {
	simulatedNowMs = 0U;
	SimulatedLink link(macB);
	ServerInterfaceType host(link);
	AddressServer(host);
	ServerType server(host);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);

	std::array<uint8, 300> message{};
	std::size_t messageLength = BuildDiscover(message, macX);
	std::array<uint8, 400> frame{};
	std::size_t frameLength = BuildFrame(frame, Ipv4Address(), broadcastMac, limitedBroadcast, portServer, std::span<const uint8>(message.data(), messageLength));
	VHAL_CHECK(frameLength > 0U);

	std::size_t before = link.SentCount();
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), frameLength)), ResultStatus::ok);
	host.Poll();
	server.Poll();
	VHAL_CHECK_EQ(link.SentCount(), before + 1U);

	std::span<const uint8> answer = link.SentFrame(before);
	VHAL_CHECK(std::equal(macX.bytes, macX.bytes + MacAddress::size, answer.begin()));
	VHAL_CHECK(IpDestinationOfFrame(answer) == poolFirst);
	VHAL_CHECK_EQ(UdpSourcePortOfFrame(answer), portServer);
	VHAL_CHECK_EQ(UdpDestinationPortOfFrame(answer), portClient);

	// The cache holds no entry for the address: a SendTo to it starts an ARP request, not a frame to the client's MAC address.
	UdpSocket plain = Opened(host.OpenUdp(portNobody));
	const std::array<uint8, 5> hello = { 0x68, 0x65, 0x6C, 0x6C, 0x6F };
	VHAL_CHECK_EQ(host.SendTo(plain, Endpoint{ poolFirst, portClient }, hello), ResultStatus::ok);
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
	TestUnspecifiedFragmentIsBadSource();
	TestSendToMac();
	TestWithoutTheOption();
	return VhalCheck::Finish("TestInterfaceDhcpServer");
}
