// expect: TcpIp: TcpMaximumSegmentLifetimeMs() needs at least 1 ms
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().Tcp().TcpMaximumSegmentLifetimeMs(0U).Check());
