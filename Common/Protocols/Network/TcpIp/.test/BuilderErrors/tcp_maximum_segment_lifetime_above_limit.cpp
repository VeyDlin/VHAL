// expect: TcpIp: TcpMaximumSegmentLifetimeMs() takes at most 1073741823 ms
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().Tcp().TcpMaximumSegmentLifetimeMs(0x40000000U).Check());
