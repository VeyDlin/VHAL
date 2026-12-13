// expect: TcpIp: ArpPending() needs at least 1 frame
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().ArpPending(0U).Check());
