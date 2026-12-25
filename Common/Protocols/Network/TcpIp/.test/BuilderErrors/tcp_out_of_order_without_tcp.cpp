// expect: TcpIp: TcpOutOfOrder() needs Tcp(): the ranges belong to the connections
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().TcpOutOfOrder(4U).Check());
