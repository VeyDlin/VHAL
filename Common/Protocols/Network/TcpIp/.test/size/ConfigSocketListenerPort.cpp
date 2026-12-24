// The listener port over the interface with Tcp(1) and TcpListeners(1), without Statistics(), as a server uses it: the port listens on port 80, the
// peer's SYN and ACK come through the link, the port accepts the connection, reads 8 bytes, writes 8 bytes and closes the connection, and then
// the listener. The row of this program is its cost over BaselineInterface.cpp.
#include "SizeTcpLink.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


inline constexpr auto BuildSizeListenerPortInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Random<&SizeRandom>().Tcp(1U).TcpListeners(1U);
}


using SizeListenerPortInterface = TcpIp::Interface<&BuildSizeListenerPortInterface>;
using SizeListenerPortRunner = CooperativeRunner<SizeListenerPortInterface>;
using SizeListenerPort = SocketListenerPort<SizeListenerPortRunner, 1U>;


// The link, the interface, the runner and the listener port are globals, so their storage is in the image's data and bss.
SizeTcpLink sizeLink;
SizeListenerPortInterface sizeListenerStack(sizeLink);
SizeListenerPortRunner sizeListenerRunner(sizeListenerStack);
SizeListenerPort sizeListenerPort(sizeListenerRunner);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeListenerStack.SetAddress(SizeOwnAddress(), Ipv4Address(255, 255, 255, 0), SizeGatewayAddress())));

	SocketListenerAdapter::Parameters parameters;
	parameters.port = 80U;
	parameters.backlog = 1U;
	SizeSink(static_cast<uint32>(sizeListenerPort.SetParameters(parameters)));
	sizeListenerPort.SetAcceptTimeout(0U);
	sizeLink.OfferFrame(std::span<const uint8>(sizeArpReplyFromGateway));
	sizeListenerStack.Poll();

	TcpIp::TcpSegment syn = SizeSegment(40000U, 80U, 20480U, 0U, TcpIp::TcpSegment::flagSyn, 4096U);
	syn.maximumSegmentSize = 1000U;
	sizeLink.OfferSegment(syn);
	sizeListenerStack.Poll();
	uint32 initialSequence = sizeLink.LastSequence();
	uint16 localPort = sizeLink.LastSourcePort();

	TcpIp::TcpSegment ack = SizeSegment(40000U, localPort, 20481U, initialSequence + 1U, TcpIp::TcpSegment::flagAcknowledge, 4096U);
	sizeLink.OfferSegment(ack);
	sizeListenerStack.Poll();

	Result<SocketAdapter *> accepted = sizeListenerPort.Accept();
	SizeSink(static_cast<uint32>(accepted.IsOk()));
	if (accepted.IsErr()) {
		return;
	}

	SocketAdapter& connection = *accepted.Value();
	connection.SetIoTimeout(0U);
	std::array<uint8, 8> peerData{};
	TcpIp::TcpSegment peerSegment = SizeSegment(40000U, 80U, 20481U, initialSequence + 1U, static_cast<uint8>(TcpIp::TcpSegment::flagAcknowledge | TcpIp::TcpSegment::flagPush), 4096U);
	peerSegment.data = std::span<const uint8>(peerData);
	sizeLink.OfferSegment(peerSegment);
	sizeListenerStack.Poll();

	std::array<uint8, 8> buffer{};
	SizeSink(static_cast<uint32>(connection.ReadByteArray(buffer.data(), 8U).IsOk()));
	std::array<uint8, 8> data{};
	SizeSink(static_cast<uint32>(connection.WriteByteArray(data.data(), 8U)));
	SizeSink(static_cast<uint32>(connection.Close()));

	TcpIp::TcpSegment peerFin = SizeSegment(40000U, 80U, 20489U, initialSequence + 9U, static_cast<uint8>(TcpIp::TcpSegment::flagFin | TcpIp::TcpSegment::flagAcknowledge), 4096U);
	sizeLink.OfferSegment(peerFin);
	sizeListenerStack.Poll();
	SizeSink(static_cast<uint32>(sizeListenerPort.Close()));
}
