// expect: TcpIp: ArpCache() needs at least 1 entry
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().ArpCache(0U).Check());
