#include "SimCheck.h"
#include "Chains.h"
#include <Protocols/Vub/Builder.h>
#include <Protocols/Vub/Framing/Gap.h>
#include <Protocols/Vub/Layer/KeepAlive.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Stack.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <type_traits>
#include <utility>


// The options of a built-in block are template arguments of the block the stack stores. The chain's options are the stored type's, so a
// stored Reliable with Retries(5) is ReliableOf with the options as its last template argument, and its options are constants.
constexpr Vub::ReliableOptions<32, 4> FiveRetries{.retries = 5};


using FiveStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Reliable>().Retries(5)
		.Link<PacketEnd>()
		.MaxPayload(32)
		.ReceiveQueue(3)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


using DefaultStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Reliable>()
		.Link<PacketEnd>()
		.MaxPayload(32)
		.ReceiveQueue(3)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


// The stored Reliable is the layer with the chain's options; a layer with no option set is the default layer.
static_assert(std::is_same_v<std::remove_reference_t<decltype(std::declval<FiveStack&>().Find<Vub::Reliable>())>,
	Vub::ReliableOf<32, 4, false, 1, FiveRetries>>);
static_assert(std::is_same_v<std::remove_reference_t<decltype(std::declval<DefaultStack&>().Find<Vub::Reliable>())>, Vub::Reliable>);
static_assert(FiveRetries.retries == 5);
static_assert(Vub::ReliableOf<32, 4, false, 1, FiveRetries>::options.retries == 5);
static_assert(Vub::Reliable::options.retries == 3);
static_assert(std::is_same_v<Vub::Reliable, Vub::ReliableOf<32, 4, false, 1, Vub::ReliableOptions<32, 4>{}>>);


// Options that are on take no RAM: the layer with Retries(5) is as large as the default layer.
static_assert(sizeof(Vub::ReliableOf<32, 4, false, 1, FiveRetries>) == sizeof(Vub::Reliable));


// A gap block given its options in the chain is stored with them as template arguments; SetBaud still changes its baud rate.
using GapStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Framing<Vub::Gap>().GapUs(1000).Baud(9600)
		.Link<StreamEnd>()
		.MaxPayload(32)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


constexpr Vub::GapOptions GapValue{.gapUs = 1000, .baud = 9600};
static_assert(std::is_same_v<std::remove_reference_t<decltype(std::declval<GapStack&>().Find<Vub::Gap>())>, Vub::GapOf<GapValue>>);


// A keep-alive layer given its times in the chain is stored with them as template arguments.
using KeepAliveStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::KeepAlive>()
		.QuietTime(1000)
		.DownTime(3000)
		.Link<PacketEnd>()
		.MaxPayload(40)
		.ReceiveQueue(4)
		.OnReceive<&TestReceive>()
		.Clock<&TestClock>();
}>;


constexpr Vub::KeepAliveOptions KeepAliveValue{.quietUs = 1000, .downUs = 3000};
static_assert(std::is_same_v<std::remove_reference_t<decltype(std::declval<KeepAliveStack&>().Find<Vub::KeepAlive>())>,
	Vub::KeepAliveOf<KeepAliveValue>>);


void TestConfiguredStackRuns() {
	PacketLine line(Vub::Faults{});
	FiveStack stack(line.a);
	stack.Find<Vub::Reliable>().SetSession(0x1234);
	SIM_EXPECT(stack.Find<Vub::Reliable>().options.retries == 5);
}


int main() {
	TestConfiguredStackRuns();
	return SimFinish("TestVubConfigured");
}
