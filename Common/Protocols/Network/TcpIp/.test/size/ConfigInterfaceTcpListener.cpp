// The interface with Tcp(1) and one listener, without Statistics(), as a server uses it: an address is set, the listener opens port 80, a peer's SYN
// is answered with a SYN,ACK and its ACK establishes the connection, the connection is accepted, 8 bytes come in and 8 go out, and the connection
// is closed by our CloseTcp and the peer's FIN, after which the listener is closed. The row of this program is its cost over BaselineInterface.cpp.
#include "SizeTcpLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


inline constexpr auto BuildSizeTcpListenerInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Random<&SizeRandom>().Tcp(1U).TcpListeners(1U);
}


using SizeTcpListenerInterface = TcpIp::Interface<&BuildSizeTcpListenerInterface>;


// The link and the interface are globals, so their storage is in the image's data and bss, and the RAM of the row is the interface's object with
// its two rings of 2048 bytes and its listener table.
SizeTcpLink sizeLink;
SizeTcpListenerInterface sizeStack(sizeLink);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeStack.SetAddress(SizeOwnAddress(), Ipv4Address(255, 255, 255, 0), SizeGatewayAddress())));

	Result<TcpIp::TcpListener> listener = sizeStack.ListenTcp(80U);
	SizeSink(static_cast<uint32>(listener.IsOk()));
	sizeLink.OfferFrame(std::span<const uint8>(sizeArpReplyFromGateway));
	sizeStack.Poll();

	TcpIp::TcpSegment syn = SizeSegment(40000U, 80U, 20480U, 0U, TcpIp::TcpSegment::flagSyn, 4096U);
	syn.maximumSegmentSize = 1000U;
	sizeLink.OfferSegment(syn);
	sizeStack.Poll();
	uint32 initialSequence = sizeLink.LastSequence();
	uint16 localPort = sizeLink.LastSourcePort();

	TcpIp::TcpSegment ack = SizeSegment(40000U, localPort, 20481U, initialSequence + 1U, TcpIp::TcpSegment::flagAcknowledge, 4096U);
	sizeLink.OfferSegment(ack);
	sizeStack.Poll();

	Result<TcpIp::TcpSocket> accepted = sizeStack.AcceptTcp(listener.Value());
	SizeSink(static_cast<uint32>(accepted.IsOk()));
	TcpIp::TcpSocket socket = accepted.Value();

	std::array<uint8, 8> peerData{};
	TcpIp::TcpSegment peerSegment = SizeSegment(40000U, 80U, 20481U, initialSequence + 1U, static_cast<uint8>(TcpIp::TcpSegment::flagAcknowledge | TcpIp::TcpSegment::flagPush), 4096U);
	peerSegment.data = std::span<const uint8>(peerData);
	sizeLink.OfferSegment(peerSegment);
	sizeStack.Poll();

	std::array<uint8, 8> buffer{};
	SizeSink(static_cast<uint32>(sizeStack.ReceiveTcp(socket, buffer).IsOk()));
	std::array<uint8, 8> data{};
	SizeSink(static_cast<uint32>(sizeStack.SendTcp(socket, data).IsOk()));
	SizeSink(static_cast<uint32>(sizeStack.CloseTcp(socket)));

	TcpIp::TcpSegment peerFin = SizeSegment(40000U, 80U, 20489U, initialSequence + 9U, static_cast<uint8>(TcpIp::TcpSegment::flagFin | TcpIp::TcpSegment::flagAcknowledge), 4096U);
	sizeLink.OfferSegment(peerFin);
	sizeStack.Poll();
	SizeSink(static_cast<uint32>(sizeStack.CloseTcpListener(listener.Value())));
}
