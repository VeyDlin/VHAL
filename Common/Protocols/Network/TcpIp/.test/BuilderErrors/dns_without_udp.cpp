// expect: TcpIp: DnsClient needs an interface built with Udp()
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

inline constexpr auto BuildWithoutUdp() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>();
}

using StackWithoutUdp = TcpIp::Interface<&BuildWithoutUdp>;

void DeclareClient(StackWithoutUdp& stack, uint32 (*randomSource)()) {
	TcpIp::DnsClient<StackWithoutUdp> client(stack, randomSource);
}
