// expect: TcpIp: DhcpClient needs an interface built with Dhcp()
#include <Protocols/Network/TcpIp/DhcpClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomValue();


inline constexpr auto BuildWithoutDhcp() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>().Udp(2U);
}


using WithoutDhcpInterface = TcpIp::Interface<&BuildWithoutDhcp>;
using WithoutDhcpClient = TcpIp::DhcpClient<WithoutDhcpInterface>;


// Naming the client's type with an object of it instantiates the class, and so its static_assert.
inline void DeclareClient(WithoutDhcpInterface& networkInterface) {
	WithoutDhcpClient client(networkInterface, &RandomValue);
	static_cast<void>(client);
}
