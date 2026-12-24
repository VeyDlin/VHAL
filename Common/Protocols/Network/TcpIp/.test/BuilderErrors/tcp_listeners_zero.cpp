// expect: TcpIp: TcpListeners() needs at least 1 listener
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().Tcp(1U).TcpListeners(0U).Check());
