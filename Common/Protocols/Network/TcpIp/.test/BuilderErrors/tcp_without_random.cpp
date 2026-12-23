// expect: TcpIp: Tcp() needs Random<&fn>(): the initial sequence numbers and the ports are drawn from it
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Tcp().Check());
