// The interface with Udp(4) and Statistics(): the same calls as ConfigInterfaceUdp.cpp, with the UDP counters and the interface counters read back.
// The row of this program is its cost over BaselineInterface.cpp, so the difference from the Udp row is what Statistics() adds to the module.
#include "SizeLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


inline constexpr auto BuildSizeUdpStatisticsInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Udp(4).Statistics();
}


using SizeUdpStatisticsInterface = TcpIp::Interface<&BuildSizeUdpStatisticsInterface>;


// The link and the interface are globals, as in ConfigInterfaceUdp.cpp, so that the RAM of the row is the interface's object with its counters.
SizeLink sizeLink;
SizeUdpStatisticsInterface sizeStack(sizeLink);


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
	SizeSink(sizeStack.GetUdpStatistics().datagramsReceived);
	SizeSink(static_cast<uint32>(sizeStack.CloseUdp(socket)));
}
