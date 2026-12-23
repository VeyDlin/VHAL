// expect: TcpIp: Tcp() needs a transmit buffer of at least 590 bytes
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().TransmitBufferSize(589U).Tcp().Check());
