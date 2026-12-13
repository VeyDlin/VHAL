// expect: TcpIp: MulticastGroups() needs at least 1 group
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Udp(1U).MulticastGroups(0U).Check());
