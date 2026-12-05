#include "SizeCommon.h"
#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


// The smallest instance: one Write row and its body.
constexpr RegisterScript<7> Script = RawScript<0x68, 8, 8>()
	.Write(0x10, 0x01)
	.Build();


void Measure() {
	SizeBus bus;
	TouchStubs(bus);
	RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	(void)failure;
}
