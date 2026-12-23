// expect: TcpIp: TcpGiveUpMs() needs at least 1000 ms
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().Tcp().TcpGiveUpMs(999U).Check());
