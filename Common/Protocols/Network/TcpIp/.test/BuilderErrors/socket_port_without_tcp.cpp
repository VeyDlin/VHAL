// expect: TcpIp: SocketPort needs an interface built with Tcp()
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();


inline constexpr auto BuildNoTcpStack() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>();
}


using NoTcpStack = TcpIp::Interface<&BuildNoTcpStack>;


// A cooperative runner is a valid runner, but its interface has no TCP connections to open.
static_assert(sizeof(SocketPort<CooperativeRunner<NoTcpStack>>) > 0U);
