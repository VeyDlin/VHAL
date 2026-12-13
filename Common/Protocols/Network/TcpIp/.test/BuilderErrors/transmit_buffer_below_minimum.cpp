// expect: TcpIp: TransmitBufferSize() is below the 60-byte minimum frame
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

static_assert(TcpIp::InterfaceBuilder().Clock<&NowMs>().TransmitBufferSize(59U).Check());
