// The same program as ConfigDnsCore.cpp, with a DnsClient that keeps a cache of four entries. The row of this program is its cost over
// BaselineInterface.cpp, and the difference of its row and ConfigDnsCore's row is the cache: the lookup, the store and the entries.
#include "SizeLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <optional>
#include <string_view>


uint32 SizeRandom() {
	return 0x1234U;
}


inline constexpr auto BuildSizeDnsInterface() {
	return TcpIp::InterfaceBuilder().Clock<&SizeNowMs>().Udp(2);
}


using SizeDnsInterface = TcpIp::Interface<&BuildSizeDnsInterface>;
using SizeDnsClient = TcpIp::DnsClient<SizeDnsInterface, 4U>;


// The link and the interface and the client are globals, so their storage is in the image's data and bss, as in the other configs.
SizeLink sizeLink;
SizeDnsInterface sizeStack(sizeLink);
SizeDnsClient sizeDns(sizeStack, &SizeRandom);


void SizeRun() {
	SizeSink(static_cast<uint32>(sizeStack.SetAddress(Ipv4Address(192, 168, 1, 10), Ipv4Address(255, 255, 255, 0), Ipv4Address(192, 168, 1, 1))));
	sizeStack.Poll();

	sizeDns.SetServers(Ipv4Address(192, 168, 1, 1), std::nullopt);
	SizeSink(static_cast<uint32>(sizeDns.Start(std::string_view("example.com"))));
	sizeStack.Poll();
	sizeDns.Poll();

	Result<Ipv4Address> literal = sizeDns.Resolve(std::string_view("10.0.0.1"), 0U);
	SizeSink(static_cast<uint32>(literal.IsOk()));
	Result<Ipv4Address> answer = sizeDns.GetResult();
	SizeSink(static_cast<uint32>(answer.IsOk()));
}
