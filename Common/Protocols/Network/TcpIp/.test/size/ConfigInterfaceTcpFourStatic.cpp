// The interface with Tcp(4) and its rings inside the table, without Statistics(): the program of ConfigInterfaceTcp.cpp with four connections. Each
// free slot holds its two rings of 2048 bytes, so this row costs the rings of all four slots. Its row is the cost over BaselineInterface.cpp.
#include "SizeTcpLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


inline constexpr auto BuildSizeTcpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Random<&SizeRandom>().Tcp(4U);
}


using SizeTcpInterface = TcpIp::Interface<&BuildSizeTcpInterface>;


// The link and the interface are globals, so their storage is in the image's data and bss, and the RAM of the row is the interface's object with
// its rings of the four slots.
SizeTcpLink sizeLink;
SizeTcpInterface sizeStack(sizeLink);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeStack.SetAddress(SizeOwnAddress(), Ipv4Address(255, 255, 255, 0), SizeGatewayAddress())));

	Result<TcpIp::TcpSocket> opened = sizeStack.ConnectTcp(Endpoint{ SizeGatewayAddress(), 80U });
	SizeSink(static_cast<uint32>(opened.IsOk()));
	TcpIp::TcpSocket socket = opened.Value();
	sizeLink.OfferFrame(std::span<const uint8>(sizeArpReplyFromGateway));
	sizeStack.Poll();
	uint32 initialSequence = sizeLink.LastSequence();
	uint16 localPort = sizeLink.LastSourcePort();

	TcpIp::TcpSegment synAck = SizeSegment(80U, localPort, 20480U, initialSequence + 1U, static_cast<uint8>(TcpIp::TcpSegment::flagSyn | TcpIp::TcpSegment::flagAcknowledge), 4096U);
	synAck.maximumSegmentSize = 1000U;
	sizeLink.OfferSegment(synAck);
	sizeStack.Poll();

	std::array<uint8, 8> data{};
	SizeSink(static_cast<uint32>(sizeStack.SendTcp(socket, data).IsOk()));

	std::array<uint8, 8> peerData{};
	TcpIp::TcpSegment peerSegment = SizeSegment(80U, localPort, 20481U, initialSequence + 9U, static_cast<uint8>(TcpIp::TcpSegment::flagAcknowledge | TcpIp::TcpSegment::flagPush), 4096U);
	peerSegment.data = std::span<const uint8>(peerData);
	sizeLink.OfferSegment(peerSegment);
	sizeStack.Poll();

	std::array<uint8, 8> buffer{};
	SizeSink(static_cast<uint32>(sizeStack.ReceiveTcp(socket, buffer).IsOk()));
	SizeSink(static_cast<uint32>(sizeStack.CloseTcp(socket)));

	TcpIp::TcpSegment peerFin = SizeSegment(80U, localPort, 20489U, initialSequence + 10U, static_cast<uint8>(TcpIp::TcpSegment::flagFin | TcpIp::TcpSegment::flagAcknowledge), 4096U);
	sizeLink.OfferSegment(peerFin);
	sizeStack.Poll();
}
