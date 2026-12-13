// expect: TcpIp: TransmitBufferSize() is above the largest Ethernet frame
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().TransmitBufferSize(1515U).Check());
