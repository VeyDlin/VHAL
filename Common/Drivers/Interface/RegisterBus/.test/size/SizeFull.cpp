#include "SizeCommon.h"
#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include <array>


// The full ten-op instance, one row per op.
constexpr std::array<uint8, 2> burstBytes{ 0xAA, 0x55 };
constexpr RegisterScript<45> Script = RawScript<0x68, 8, 8>()
	.Write(0x10, 0x01)
	.WriteVerified(0x11, 0x02, 0xFF)
	.Expect(0x12, 0x03, 0xFF)
	.Modify(0x13, 0x07, 0x05)
	.Delay(1)
	.Poll(0x14, 0x01, 0x01, 5)
	.BurstRead(0x15, 2)
	.BurstWrite(0x17, burstBytes.data(), 2)
	.Bank(0x7F, 0x01)
	.WriteList({ { 0x18, 0x06 }, { 0x19, 0x07 } })
	.Build();


void Measure() {
	SizeBus bus;
	TouchStubs(bus);
	std::array<uint8, 2> buffer{};
	RegisterImageView view{};
	view.buffer = buffer;
	RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), view);
	(void)failure;
}
