// expect: TcpIp: TcpBuffersFromAllocator() needs Tcp(): the buffers belong to the connections
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().TcpBuffersFromAllocator().Check());
