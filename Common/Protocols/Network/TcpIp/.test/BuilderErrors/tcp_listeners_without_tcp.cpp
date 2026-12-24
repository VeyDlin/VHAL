// expect: TcpIp: TcpListeners() needs Tcp(): a listener takes its connections from the table of Tcp()
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().TcpListeners(1U).Check());
