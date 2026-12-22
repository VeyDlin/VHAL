// The interface with Udp(2) and the DHCP server, without Statistics(), as an application builds it: the interface gets its address, the server starts
// on a four-address pool, a Poll takes the waiting messages and runs the timers, the lease count is read, and the server stops. The row of this
// program is its cost over BaselineInterface.cpp. The clock is the size program's.
#include "SizeLink.h"
#include <Protocols/Network/TcpIp/DhcpServer.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


inline constexpr auto BuildSizeDhcpServerInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Udp(2).DhcpServer();
}


using SizeDhcpServerInterface = TcpIp::Interface<&BuildSizeDhcpServerInterface>;
using SizeDhcpServer = TcpIp::DhcpServer<SizeDhcpServerInterface, 4U>;


// The link, the interface and the server are globals, so their storage is in the image's data and bss, and the RAM of the row is their objects.
SizeLink sizeServerLink;
SizeDhcpServerInterface sizeServerStack(sizeServerLink);
SizeDhcpServer sizeServer(sizeServerStack);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeServerStack.SetAddress(Ipv4Address(192, 168, 1, 1), Ipv4Address(255, 255, 255, 0), Ipv4Address())));
	TcpIp::DhcpServerSettings settings;
	settings.firstAddress = Ipv4Address(192, 168, 1, 100);
	SizeSink(static_cast<uint32>(sizeServer.Start(settings)));
	sizeServerStack.Poll();
	sizeServer.Poll();
	SizeSink(static_cast<uint32>(sizeServer.ActiveLeases()));
	sizeServer.Stop();
}
