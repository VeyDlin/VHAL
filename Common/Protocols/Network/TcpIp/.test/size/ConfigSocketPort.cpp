// The socket port over the interface with Tcp(1) and without Statistics(), as an application uses it: the port is set up with its default
// parameters and opens to the gateway (the ARP reply is offered before the open, and the link answers the SYN with the gateway's SYN,ACK), writes
// 8 bytes, reads 8 bytes that the gateway offers, and closes. The row of this program is its cost over BaselineInterface.cpp.
#include "SizeSocketLink.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


inline constexpr auto BuildSizePortInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Random<&SizeRandom>().Tcp(1U);
}


using SizePortInterface = TcpIp::Interface<&BuildSizePortInterface>;
using SizePortRunner = CooperativeRunner<SizePortInterface>;
using SizeSocketPort = SocketPort<SizePortRunner>;


// The link, the interface, the runner and the port are globals, so their storage is in the image's data and bss.
SizeSocketLink sizeSocketLink;
SizePortInterface sizePortStack(sizeSocketLink);
SizePortRunner sizePortRunner(sizePortStack);
SizeSocketPort sizeSocketPort(sizePortRunner);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizePortStack.SetAddress(SizeOwnAddress(), Ipv4Address(255, 255, 255, 0), SizeGatewayAddress())));
	SizeSink(static_cast<uint32>(sizeSocketPort.SetParameters(SocketAdapter::Parameters{})));

	sizeSocketLink.OfferFrame(std::span<const uint8>(sizeArpReplyFromGateway));
	SizeSink(static_cast<uint32>(sizeSocketPort.Open("192.168.1.1", 80U)));

	std::array<uint8, 8> data{};
	SizeSink(static_cast<uint32>(sizeSocketPort.WriteByteArray(data.data(), 8U)));

	std::array<uint8, 8> peerData{};
	TcpIp::TcpSegment peerSegment = SizeSegment(80U, sizeSocketLink.LastSourcePort(), 20481U, sizeSocketLink.LastSequence() + 8U, static_cast<uint8>(TcpIp::TcpSegment::flagAcknowledge | TcpIp::TcpSegment::flagPush), 4096U);
	peerSegment.data = std::span<const uint8>(peerData);
	sizeSocketLink.OfferSegment(peerSegment);

	std::array<uint8, 8> buffer{};
	SizeSink(static_cast<uint32>(sizeSocketPort.ReadByteArray(buffer.data(), 8U).IsOk()));
	SizeSink(static_cast<uint32>(sizeSocketPort.Close()));
}
