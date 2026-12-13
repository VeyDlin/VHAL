// The interface with Udp(2) and the DHCP client, without Statistics(), as an application builds it: the client starts, which opens its socket and
// sends the DHCPDISCOVER, a Poll takes the waiting replies and runs the timers, the state is read, and the client releases. The row of this program
// is its cost over BaselineInterface.cpp. The random function is a constant: the size is that of the code, not of the values it returns.
#include "SizeLink.h"
#include <Protocols/Network/TcpIp/DhcpClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


inline constexpr auto BuildSizeDhcpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Udp(2).Dhcp();
}


using SizeDhcpInterface = TcpIp::Interface<&BuildSizeDhcpInterface>;
using SizeDhcpClient = TcpIp::DhcpClient<SizeDhcpInterface>;


uint32 SizeDhcpRandom() {
	return 0x12345678U;
}


// The link, the interface and the client are globals, so their storage is in the image's data and bss, and the RAM of the row is their objects.
SizeLink sizeDhcpLink;
SizeDhcpInterface sizeDhcpStack(sizeDhcpLink);
SizeDhcpClient sizeDhcpClient(sizeDhcpStack, &SizeDhcpRandom);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeDhcpClient.Start()));
	sizeDhcpStack.Poll();
	sizeDhcpClient.Poll();
	SizeSink(static_cast<uint32>(sizeDhcpClient.GetState()));
	SizeSink(static_cast<uint32>(sizeDhcpClient.Release()));
}
