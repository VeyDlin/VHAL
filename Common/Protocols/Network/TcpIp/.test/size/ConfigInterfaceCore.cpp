// The interface without Statistics(), as an application uses it: the address is set, a Poll takes an ARP request and an echo request, and a
// datagram is sent through SendIpv4(). The row of this program is its cost over BaselineInterface.cpp.
#include "SizeLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


inline constexpr auto BuildSizeCoreInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>();
}


using SizeCoreInterface = TcpIp::Interface<&BuildSizeCoreInterface>;


// SendIpv4() is protected in the interface, and the program sends through it the way a protocol module does.
class SizeCoreStack : public SizeCoreInterface {
public:
	using SizeCoreInterface::SizeCoreInterface;
	using SizeCoreInterface::SendIpv4;
};


// The link and the interface are globals, so their storage is in the image's data and bss, and the RAM of the row is the interface's object.
SizeLink sizeLink;
SizeCoreStack sizeStack(sizeLink);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeStack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1))));
	sizeStack.Poll();

	std::array<uint8, 8> data{};
	SizeSink(static_cast<uint32>(sizeStack.SendIpv4(Ipv4Address(192, 168, 1, 1), 1, std::span<const uint8>(data))));
}
