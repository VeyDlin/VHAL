#include "SizeCommon.h"
#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterImage.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


// The image path: one Write row whose value comes from an image slot. The instance has Write and the UsesImage branch.
constexpr auto Config = RegisterDescriptor<uint8>(0x68, 0x1A).ReadWrite();
using Image = RegisterImage<Config>;
constexpr RegisterScript<7> Script = ScriptBuilder<0x68, RegisterTable::Holding>()
	.WriteFromSlot<Config>(0)
	.Build();


void Measure() {
	SizeBus bus;
	TouchStubs(bus);
	Image image{};
	RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), image.View());
	(void)failure;
}
