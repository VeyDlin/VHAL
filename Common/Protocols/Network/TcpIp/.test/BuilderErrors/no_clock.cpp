// expect: TcpIp: Clock<&fn>() is missing
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>


static_assert(TcpIp::InterfaceBuilder().Check());
