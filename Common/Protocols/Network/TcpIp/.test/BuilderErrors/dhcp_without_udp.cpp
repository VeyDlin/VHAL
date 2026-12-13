// expect: TcpIp: Dhcp() needs Udp(): the DHCP client's socket is a UDP socket
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Dhcp().Check());
