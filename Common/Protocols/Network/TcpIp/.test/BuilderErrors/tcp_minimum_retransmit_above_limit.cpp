// expect: TcpIp: TcpMinimumRetransmitMs() takes at most 60000 ms
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().Tcp().TcpMinimumRetransmitMs(60001U).Check());
