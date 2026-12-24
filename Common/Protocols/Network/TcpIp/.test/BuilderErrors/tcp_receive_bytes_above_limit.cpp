// expect: TcpIp: Tcp() takes a receive ring of at most 65535 bytes
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().Tcp(1U, 2048U, 65536U).Check());
