// expect: TcpIp: TcpOutOfOrder() needs at least 1 range
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().Tcp(1U).TcpOutOfOrder(0U).Check());
