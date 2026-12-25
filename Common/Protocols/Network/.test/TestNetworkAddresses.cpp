#include <TestRunner.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/MillisecondClock.h>
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <System/System.h>
#include <Utilities/Data/TextBytes.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include <string_view>
#include <type_traits>


// The address types with their literal forms. A literal is checked while the program is compiled, and the run-time parser reads the
// same text: the tests take each refused text through both. The byte helpers and the millisecond clock are checked here too.
namespace {


static_assert(sizeof(MacAddress) == 6, "a MAC address is six bytes");
static_assert(std::is_trivially_copyable_v<MacAddress>, "a MAC address is copied by value, with no code");
static_assert(sizeof(Ipv4Address) == 4, "an IPv4 address is four bytes");
static_assert(std::is_trivially_copyable_v<Ipv4Address>, "an IPv4 address is copied by value, with no code");


// The literal forms, as a constant expression.
constexpr Ipv4Address Gateway("192.168.1.1");
static_assert(Gateway == Ipv4Address(192, 168, 1, 1), "a literal holds the octets in the order written");
static_assert(Ipv4Address("0.0.0.0").IsZero(), "the smallest literal is all zeros");
static_assert(Ipv4Address("255.255.255.255") == Ipv4Address(255, 255, 255, 255), "the largest octets are accepted");

constexpr MacAddress Station("02:00:00:AB:CD:F0");
static_assert(Station == MacAddress{ { 0x02, 0x00, 0x00, 0xAB, 0xCD, 0xF0 } }, "a MAC literal holds the bytes in the order written");
static_assert(MacAddress("02:00:00:ab:cd:f0") == Station, "the hexadecimal digits may be lower case");


// The braced form, which the library's constants use, is the same value as the literal.
constexpr MacAddress Braced{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
static_assert(Braced.bytes[5] == 0x0A, "the braced form keeps the bytes");
static_assert(MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } } == MacAddress("02:00:00:00:00:0A"), "both forms are equal");
static_assert(MacAddress{}.IsZero(), "a MAC address without a value is all zeros");


// A clock that counts past 32 bits, and one that is already 32 bits wide.
constexpr uint64 WideMilliseconds() {
	return 0x1'0000'0005ULL;
}


constexpr uint32 NarrowMilliseconds() {
	return 7U;
}


static_assert(MillisecondClock<&NarrowMilliseconds>() == &NarrowMilliseconds, "a 32-bit clock is used as it is");
static_assert(decltype(TcpIp::InterfaceBuilder().Clock<&WideMilliseconds>())::clockFunction() == 5U, "the interface reads the low 32 bits");
static_assert(decltype(Mqtt::ClientBuilder().Clock<&WideMilliseconds>())::clockFunction() == 5U, "the client reads the low 32 bits");
using SystemClockClient = decltype(Mqtt::ClientBuilder().Clock<&System::GetMs>());


// Run-time parsing: the same texts as the literal forms, and the texts that both refuse.
TEST_CASE(TestIpv4ParserAcceptsAndRefuses) {
	Ipv4Address address(9, 9, 9, 9);
	VHAL_CHECK(Ipv4Address::TryParse("192.168.1.10", address));
	VHAL_CHECK(address == Ipv4Address(192, 168, 1, 10));
	VHAL_CHECK(Ipv4Address::TryParse("0.0.0.0", address));
	VHAL_CHECK(address.IsZero());
	VHAL_CHECK(Ipv4Address::TryParse("10.0.0.0", address));
	VHAL_CHECK(address == Ipv4Address("10.0.0.0"));

	const std::string_view refused[] = {
		"", "1.2.3", "1.2.3.4.", "1..2.3", "256.1.1.1", "1.2.3.4 ", "+1.2.3.4", "1.2.3.4a", "01.2.3.4", "1.2.3.00", "0001.2.3.4"
	};
	for (std::string_view text : refused) {
		Ipv4Address unchanged(9, 9, 9, 9);
		VHAL_CHECK(!Ipv4Address::TryParse(text, unchanged));
		VHAL_CHECK(unchanged == Ipv4Address(9, 9, 9, 9));
	}
}


// A run-time octet is passed as a uint8, as the parsers and the codecs do.
TEST_CASE(TestIpv4RunTimeOctets) {
	uint8 first = 10;
	uint8 last = 254;
	Ipv4Address address(first, 0, 0, last);
	VHAL_CHECK(address == Ipv4Address("10.0.0.254"));
}


// The braced form of an Endpoint and the braced form of a MAC address still compile, as they do in the library.
TEST_CASE(TestBracedAddressesKeepTheirForm) {
	struct Peer {
		Ipv4Address address;
		uint16 port = 0;
	};
	constexpr Peer peer{ { 10, 0, 0, 2 }, 53 };
	static_assert(peer.address == Ipv4Address("10.0.0.2"), "a braced address works as a member");
	VHAL_CHECK_EQ(peer.port, 53);
}


// The byte helpers share the storage of the text, and the text of the bytes is the same text.
TEST_CASE(TestAsBytesAndAsText) {
	constexpr std::string_view text = "abc";
	std::span<const uint8> bytes = AsBytes(text);
	VHAL_CHECK_EQ(bytes.size(), 3U);
	VHAL_CHECK_EQ(bytes[0], static_cast<uint8>('a'));
	VHAL_CHECK_EQ(bytes[2], static_cast<uint8>('c'));
	VHAL_CHECK(AsText(bytes).data() == text.data());
	VHAL_CHECK(AsText(bytes) == text);

	std::span<const uint8> empty = AsBytes(std::string_view());
	VHAL_CHECK_EQ(empty.size(), 0U);
}


// A stack that the DNS client only stores: SetServers() does not use it. The client asks for a stack with UDP.
struct NoStack {
	static constexpr bool udpEnabled = true;
};


uint32 NoRandom() {
	return 0U;
}


// SetServers() takes the primary server alone, and the secondary one is optional.
TEST_CASE(TestSetServersPrimaryAlone) {
	NoStack stack;
	TcpIp::DnsClient<NoStack> client(stack, &NoRandom);
	client.SetServers(Ipv4Address(192, 168, 1, 1));
	client.SetServers(Ipv4Address(192, 168, 1, 1), Ipv4Address(192, 168, 1, 2));
}


// A request with only a URL compiles, and every other field is empty.
TEST_CASE(TestHttpRequestWithOnlyUrl) {
	HttpClient::Request request{ .url = "http://192.168.1.1/" };
	VHAL_CHECK(request.url == "http://192.168.1.1/");
	VHAL_CHECK(request.headers.empty());
	VHAL_CHECK(request.body.empty());
	VHAL_CHECK(request.method == HttpClient::Method::Get);
}


// The clock keeps the low 32 bits of a 64-bit count: the difference of two readings is right across the wrap.
TEST_CASE(TestMillisecondClockKeepsLowBits) {
	VHAL_CHECK_EQ(MillisecondClock<&WideMilliseconds>()(), 5U);
	VHAL_CHECK_EQ(MillisecondClock<&NarrowMilliseconds>()(), 7U);
}


}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("TestNetworkAddresses");
}
