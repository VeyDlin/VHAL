// The interface with Statistics(): the same calls as ConfigInterfaceCore.cpp, and the counters read back. The row of this program is its cost
// over BaselineInterface.cpp, so the difference from the core row is what Statistics() adds.
#include "SizeLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <span>


inline constexpr auto BuildSizeStatisticsInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Statistics();
}


using SizeStatisticsInterface = TcpIp::Interface<&BuildSizeStatisticsInterface>;


class SizeStatisticsStack : public SizeStatisticsInterface {
public:
	using SizeStatisticsInterface::SizeStatisticsInterface;
	using SizeStatisticsInterface::SendIpv4;
};


// The link and the interface are globals, as in ConfigInterfaceCore.cpp, so that the RAM of the row is the interface's object with its counters.
SizeLink sizeLink;
SizeStatisticsStack sizeStack(sizeLink);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeStack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1))));
	sizeStack.Poll();

	std::array<uint8, 8> data{};
	SizeSink(static_cast<uint32>(sizeStack.SendIpv4(Ipv4Address(192, 168, 1, 1), 1, std::span<const uint8>(data))));
	SizeSink(sizeStack.GetStatistics().framesReceived);
}
