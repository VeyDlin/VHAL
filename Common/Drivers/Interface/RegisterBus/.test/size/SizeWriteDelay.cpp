#include "SizeCommon.h"
#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


// A two-op instance: Write and Delay.
constexpr RegisterScript<10> Script = RawScript<0x68, 8, 8>()
	.Write(0x10, 0x01)
	.Delay(10)
	.Build();


void Measure() {
	SizeBus bus;
	TouchStubs(bus);
	RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	(void)failure;
}
