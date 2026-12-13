// expect: no matching function for call to
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();

inline constexpr auto BuildWithoutUdp() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>();
}

void OpenOnStackWithoutUdp(TcpIp::Interface<&BuildWithoutUdp>& stack) {
	static_cast<void>(stack.OpenUdp(5000U));
}
