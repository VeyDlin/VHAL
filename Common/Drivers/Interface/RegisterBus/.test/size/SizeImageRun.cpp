#include "SizeCommon.h"
#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include <array>


// The image run path: a BurstRead into an image run. The instance has BurstRead and the UsesImage branch.
constexpr auto Accel = RegisterDescriptor<uint8>(0x68, 0x3B).ReadWrite();
constexpr auto AccelX = RegisterDescriptor<uint16>(0x68, 0x3C).ReadWrite();
using Image = RegisterImage<Accel, AccelX>;
constexpr RegisterScript<8> Script = ScriptBuilder<0x68, RegisterTable::Holding>()
	.BurstReadToRun<Accel>(3, 0)
	.Build();


void Measure() {
	SizeBus bus;
	TouchStubs(bus);
	Image image{};
	std::array<uint8, 4> scratch{};
	RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), image.View(scratch));
	(void)failure;
}
