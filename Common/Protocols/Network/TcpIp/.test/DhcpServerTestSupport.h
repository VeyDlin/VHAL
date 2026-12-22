#pragma once
// The shared parts of the DHCP server tests: the interface with UDP, the DhcpServer() hook and the statistics on the simulated wire, the server
// types, the encoder of a client's message and of the frame that carries it, and the readers of a reply that the server sent. The server is
// 192.168.1.1 on 255.255.255.0, and the client's hardware address is 02:00:00:00:00:0A (InterfaceTest::macA).
#include "InterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Protocols/Network/TcpIp/DhcpMessage.h>
#include <Protocols/Network/TcpIp/DhcpServer.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


namespace DhcpServerTest {


// The ports of the protocol (RFC 2131 section 4.1).
inline constexpr uint16 serverPort = 67U;
inline constexpr uint16 clientPort = 68U;

// The server's address, and the broadcast address of the limited broadcast.
inline constexpr Ipv4Address serverAddress(192U, 168U, 1U, 1U);
inline constexpr Ipv4Address limitedBroadcast(255U, 255U, 255U, 255U);
inline constexpr MacAddress broadcastMac{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };

// The builders of the tests, on the simulated clock. Each one is a named function, as in InterfaceTestSupport.h.
inline constexpr auto BuildServerInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2U).DhcpServer().Statistics();
}


inline constexpr auto BuildBareServerInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Udp(2U).DhcpServer();
}


using ServerInterface = TcpIp::Interface<&BuildServerInterface>;
using BareServerInterface = TcpIp::Interface<&BuildBareServerInterface>;

// The pool of the main tests: four addresses from 192.168.1.100.
inline constexpr std::size_t poolLeases = 4U;
using Server = TcpIp::DhcpServer<ServerInterface, poolLeases>;
using SingleServer = TcpIp::DhcpServer<ServerInterface, 1U>;
using BareServer = TcpIp::DhcpServer<BareServerInterface, poolLeases>;

// The message types of the client's and the server's messages (RFC 2132 section 9.6).
inline constexpr uint8 typeDiscover = TcpIp::DhcpMessageType::discover;
inline constexpr uint8 typeOffer = TcpIp::DhcpMessageType::offer;
inline constexpr uint8 typeRequest = TcpIp::DhcpMessageType::request;
inline constexpr uint8 typeDecline = TcpIp::DhcpMessageType::decline;
inline constexpr uint8 typeAcknowledge = TcpIp::DhcpMessageType::acknowledge;
inline constexpr uint8 typeNegativeAcknowledge = TcpIp::DhcpMessageType::negativeAcknowledge;
inline constexpr uint8 typeRelease = TcpIp::DhcpMessageType::release;
inline constexpr uint8 typeInform = TcpIp::DhcpMessageType::inform;


// The settings of the tests: the pool from 192.168.1.100 with a one-hour lease, and no router and no DNS server.
inline TcpIp::DhcpServerSettings PoolSettings() {
	TcpIp::DhcpServerSettings settings;
	settings.firstAddress = Ipv4Address(192U, 168U, 1U, 100U);
	settings.leaseSeconds = 3600U;
	return settings;
}


// A client's message, as the test builds it. A message without a client identifier has an empty identifier span. The client's address is zero in
// DISCOVER, the request in SELECTING, and the lease's address in RENEWING.
struct ClientMessage {
	uint8 type = 0U;
	uint32 transaction = 0x11223344U;
	bool broadcast = true;
	Ipv4Address clientAddress;
	MacAddress hardware = InterfaceTest::macA;
	bool hasRequested = false;
	Ipv4Address requested;
	bool hasServer = false;
	Ipv4Address server;
	bool emptyIdentifier = false;
	std::span<const uint8> identifier;
	std::span<const uint8> extra;
	// The datagram's source address, when it is not ciaddr: a sender that is not the client, or 0.0.0.0 with a ciaddr.
	bool hasSource = false;
	Ipv4Address source;
	// The frame's source MAC address, when it is not the hardware address: a gateway's, or a valid unicast one for a hardware address that is not.
	bool hasFrameMac = false;
	MacAddress frameMac;
};


// Writes a client's message into message: the fixed part, then the options that the message has, in the order of RFC 2132. extra, when not empty,
// is written as an option of code 200 (a private code), which makes a long message. Returns the length of the message, or 0 when it does not fit.
inline std::size_t EncodeClientMessage(std::span<uint8> message, const ClientMessage& given) {
	TcpIp::DhcpMessage header;
	header.operation = TcpIp::DhcpMessage::operationRequest;
	header.transactionId = given.transaction;
	header.broadcast = given.broadcast;
	header.clientAddress = given.clientAddress;
	header.clientHardwareAddress = given.hardware;
	Result<std::size_t> headerLength = header.EncodeHeader(message);
	if (headerLength.IsErr()) {
		return 0U;
	}

	TcpIp::DhcpOptionWriter writer(message, TcpIp::DhcpMessage::optionsOffset);
	writer.AddByte(TcpIp::DhcpOptionCode::messageType, given.type);
	if (given.hasRequested) {
		writer.AddAddress(TcpIp::DhcpOptionCode::requestedAddress, given.requested);
	}

	if (given.hasServer) {
		writer.AddAddress(TcpIp::DhcpOptionCode::serverIdentifier, given.server);
	}

	if (given.emptyIdentifier || !given.identifier.empty()) {
		writer.Add(TcpIp::DhcpOptionCode::clientIdentifier, given.identifier);
	}

	if (!given.extra.empty()) {
		writer.Add(200U, given.extra);
	}

	Result<std::size_t> length = writer.Finish();
	if (length.IsErr()) {
		return 0U;
	}

	return length.Value();
}


// Writes an Ethernet frame that carries a UDP datagram from sourceAddress:sourcePort to destinationAddress:destinationPort, with data as its payload.
// The headers come from their encoders, so the checksum is the codec's. The frame must hold 34 bytes plus the UDP header and data. Returns the
// length of the frame, or 0 when an encoder refuses.
inline std::size_t BuildUdpFrame(
	std::span<uint8> frame,
	MacAddress sourceMac,
	MacAddress destinationMac,
	Ipv4Address sourceAddress,
	uint16 sourcePort,
	Ipv4Address destinationAddress,
	uint16 destinationPort,
	std::span<const uint8> data)
{
	std::span<uint8> udpArea = frame.subspan(34U);
	std::copy(data.begin(), data.end(), udpArea.begin() + 8);

	TcpIp::UdpPacket packet;
	packet.sourcePort = sourcePort;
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
	std::copy(sourceMac.bytes, sourceMac.bytes + MacAddress::size, frame.begin() + 6);
	frame[12] = 0x08U;
	frame[13] = 0x00U;
	return 34U + udpSize.Value();
}


// Puts a client's message on the server's link, as a PC sends it. The source is the message's source when it has one, else ciaddr. A source of 0.0.0.0
// goes from the frame to the limited broadcast, to the broadcast MAC address, as a PC without an address sends it. Any other source goes unicast to
// the server, to its MAC address (RFC 2131 section 4.1). The frame's source MAC is the client's hardware address unless the message gives another. The
// message is one that the server's interface takes: the caller polls the server after it.
inline bool InjectClientMessage(SimulatedLink& link, const ClientMessage& given) {
	std::array<uint8, 1200> message{};
	std::size_t messageLength = EncodeClientMessage(message, given);
	if (messageLength == 0U) {
		return false;
	}

	Ipv4Address source = given.hasSource ? given.source : given.clientAddress;
	MacAddress frameSource = given.hasFrameMac ? given.frameMac : given.hardware;
	std::array<uint8, 1500> frame{};
	std::size_t frameLength = 0U;
	if (source.IsZero()) {
		frameLength = BuildUdpFrame(
			frame,
			frameSource,
			broadcastMac,
			Ipv4Address(),
			clientPort,
			limitedBroadcast,
			serverPort,
			std::span<const uint8>(message.data(), messageLength));
	} else {
		frameLength = BuildUdpFrame(
			frame,
			frameSource,
			InterfaceTest::macB,
			source,
			clientPort,
			serverAddress,
			serverPort,
			std::span<const uint8>(message.data(), messageLength));
	}

	if (frameLength == 0U) {
		return false;
	}

	return link.Inject(std::span<const uint8>(frame.data(), frameLength)) == ResultStatus::ok;
}


// Puts an ARP reply on the link, from sender to target. The interface learns the sender's pair when the target is its own address, so a test uses
// this to teach the server the MAC address of a client before the server sends to that client's address.
inline bool InjectArpReply(SimulatedLink& link, MacAddress sender, Ipv4Address senderAddress) {
	std::array<uint8, 60> frame = InterfaceTest::ArpReplyFrame(sender, senderAddress, InterfaceTest::macB, serverAddress);
	return link.Inject(frame) == ResultStatus::ok;
}


// The readers of a reply are defined below, after the helpers that use them.
inline uint8 ReplyTypeOf(std::span<const uint8> frame);
inline TcpIp::DhcpMessage ReplyMessageOf(std::span<const uint8> frame);


// Three more clients' hardware addresses, after InterfaceTest::macX.
inline constexpr MacAddress macC{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0C } };
inline constexpr MacAddress macD{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0D } };
inline constexpr MacAddress macE{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0E } };
// The gateway's MAC address, the frame source of a message that a host behind the gateway sends to the server.
inline constexpr MacAddress gatewayMac{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0F } };


// The interface of a server: 192.168.1.1 on 255.255.255.0, on the link.
inline void AddressServer(ServerInterface& host) {
	VHAL_CHECK_EQ(host.SetAddress(serverAddress, InterfaceTest::netmask24, InterfaceTest::noAddress), ResultStatus::ok);
}


// Runs one step of the server: the interface takes the frames that waited, then the server takes its messages.
template <typename ServerType>
inline void ServeStep(ServerInterface& host, ServerType& server) {
	host.Poll();
	server.Poll();
}


// The frames that the link sent after the server's address was set. SetAddress announces the address with one gratuitous ARP (RFC 826), which is
// the first frame of every test that sets the address first, so the tests count their answers with this.
inline std::size_t AnswersSent(const SimulatedLink& link) {
	return link.SentCount() - 1U;
}


// The last frame that the link sent.
inline std::span<const uint8> LastSent(const SimulatedLink& link) {
	return link.SentFrame(link.SentCount() - 1U);
}


// Puts a message whose bytes are given on the link, from 0.0.0.0 to the limited broadcast, as a PC without an address sends it.
inline void InjectRawBroadcast(SimulatedLink& link, std::span<const uint8> message) {
	std::array<uint8, 1500> frame{};
	std::size_t length = BuildUdpFrame(frame, InterfaceTest::macA, broadcastMac, Ipv4Address(), clientPort, limitedBroadcast, serverPort, message);
	VHAL_CHECK(length > 0U);
	VHAL_CHECK_EQ(link.Inject(std::span<const uint8>(frame.data(), length)), ResultStatus::ok);
}


// Sends a DISCOVER from mac, serves it, and returns the address of the OFFER that the server sent.
template <typename ServerType>
inline Ipv4Address OfferedAddress(SimulatedLink& link, ServerInterface& host, ServerType& server, MacAddress mac) {
	ClientMessage discover;
	discover.type = typeDiscover;
	discover.hardware = mac;
	VHAL_CHECK(InjectClientMessage(link, discover));
	ServeStep(host, server);
	std::span<const uint8> frame = LastSent(link);
	VHAL_CHECK_EQ(ReplyTypeOf(frame), typeOffer);
	return ReplyMessageOf(frame).yourAddress;
}


// Takes a lease for mac: the DISCOVER, then the REQUEST for the offered address in SELECTING, and returns the acknowledged address.
template <typename ServerType>
inline Ipv4Address Bind(SimulatedLink& link, ServerInterface& host, ServerType& server, MacAddress mac) {
	Ipv4Address offered = OfferedAddress(link, host, server, mac);
	ClientMessage request;
	request.type = typeRequest;
	request.hardware = mac;
	request.hasRequested = true;
	request.requested = offered;
	request.hasServer = true;
	request.server = serverAddress;
	VHAL_CHECK(InjectClientMessage(link, request));
	ServeStep(host, server);
	VHAL_CHECK_EQ(ReplyTypeOf(LastSent(link)), typeAcknowledge);
	return offered;
}


// The lease events of a test, in order: whether each one is active and the address it names. A test resets them before it runs.
inline std::array<bool, 256> leaseActive{};
inline std::array<Ipv4Address, 256> leaseAddress{};
inline std::size_t leaseEvents = 0U;


inline void RecordLease(Ipv4Address address, const MacAddress& mac, bool active) {
	static_cast<void>(mac);
	if (leaseEvents < leaseActive.size()) {
		leaseAddress[leaseEvents] = address;
		leaseActive[leaseEvents] = active;
		leaseEvents++;
	}
}


inline void ResetLeases() {
	leaseEvents = 0U;
}


// The message type of the frame that the link sent at index, from option 53, or 0 when the frame is not a DHCP message.
inline uint8 ReplyTypeOf(std::span<const uint8> frame) {
	if (frame.size() < 42U + TcpIp::DhcpMessage::optionsOffset) {
		return 0U;
	}

	Result<TcpIp::DhcpMessage> decoded = TcpIp::DhcpMessage::Decode(frame.subspan(42U));
	if (decoded.IsErr()) {
		return 0U;
	}

	std::span<const uint8> value;
	if (!decoded.Value().options.Find(TcpIp::DhcpOptionCode::messageType, value) || value.size() != 1U) {
		return 0U;
	}

	return value[0];
}


// The DHCP message of a frame that the link sent. The frame must be a DHCP message: the tests check the frame before they read it.
inline TcpIp::DhcpMessage ReplyMessageOf(std::span<const uint8> frame) {
	Result<TcpIp::DhcpMessage> decoded = TcpIp::DhcpMessage::Decode(frame.subspan(42U));
	if (decoded.IsErr()) {
		return TcpIp::DhcpMessage();
	}

	return decoded.Value();
}


// The IPv4 destination of a frame, from bytes 30 to 33, and its UDP ports, from bytes 34 to 37.
inline Ipv4Address IpDestinationOf(std::span<const uint8> frame) {
	return Ipv4Address(frame[30], frame[31], frame[32], frame[33]);
}


inline uint16 UdpSourcePortOf(std::span<const uint8> frame) {
	return static_cast<uint16>((static_cast<uint16>(frame[34]) << 8U) | static_cast<uint16>(frame[35]));
}


inline uint16 UdpDestinationPortOf(std::span<const uint8> frame) {
	return static_cast<uint16>((static_cast<uint16>(frame[36]) << 8U) | static_cast<uint16>(frame[37]));
}


// The value of option code in a message, as a 32-bit number. Zero when the option is absent or not four bytes.
inline uint32 Uint32OptionOf(const TcpIp::DhcpMessage& message, uint8 code) {
	std::span<const uint8> value;
	if (!message.options.Find(code, value) || value.size() != 4U) {
		return 0U;
	}

	return ByteOrderCodec::Get<uint32, ByteOrder::big>(value, 0U);
}


// The address of option code in a message. Zero when the option is absent or not four bytes.
inline Ipv4Address AddressOptionOf(const TcpIp::DhcpMessage& message, uint8 code) {
	std::span<const uint8> value;
	if (!message.options.Find(code, value) || value.size() != Ipv4Address::size) {
		return Ipv4Address();
	}

	return TcpIp::AddressCodec::GetIpv4Address(value, 0U);
}


// True when the message has the option code, whatever its value.
inline bool HasOption(const TcpIp::DhcpMessage& message, uint8 code) {
	std::span<const uint8> value;
	return message.options.Find(code, value);
}


}
