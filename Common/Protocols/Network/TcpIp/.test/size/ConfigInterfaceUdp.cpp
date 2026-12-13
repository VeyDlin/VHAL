// The interface with Udp(4) and without Statistics(), as an application uses it: the address is set, a Poll takes the ARP request and the echo
// request, a socket is opened, a datagram is sent through it and one is received. The row of this program is its cost over BaselineInterface.cpp.
#include "SizeLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


inline constexpr auto BuildSizeUdpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Udp(4);
}


using SizeUdpInterface = TcpIp::Interface<&BuildSizeUdpInterface>;


// The link and the interface are globals, so their storage is in the image's data and bss, and the RAM of the row is the interface's object.
SizeLink sizeLink;
SizeUdpInterface sizeStack(sizeLink);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeStack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1))));
	sizeStack.Poll();

	Result<TcpIp::UdpSocket> opened = sizeStack.OpenUdp(5000U);
	SizeSink(static_cast<uint32>(opened.IsOk()));
	TcpIp::UdpSocket socket = opened.Value();
	std::array<uint8, 8> data{};
	SizeSink(static_cast<uint32>(sizeStack.SendTo(socket, Endpoint{ Ipv4Address(192, 168, 1, 1), 9000U }, data)));

	std::array<uint8, 8> buffer{};
	Result<TcpIp::UdpDatagram> received = sizeStack.ReceiveFrom(socket, buffer);
	SizeSink(static_cast<uint32>(received.IsOk()));
	SizeSink(static_cast<uint32>(sizeStack.CloseUdp(socket)));
}
