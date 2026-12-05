#include "SizeCommon.h"
#include <Drivers/Interface/RegisterBus/RegisterScriptRun.h>
#include <Utilities/Data/RegisterMap/RegisterScript.h>


// The vendor instance: the 41-byte ten-pair table with a delay between its two write lists. The instance has only WriteList and
// Delay, not the other eight ops.
constexpr RegisterScript<41> Script = RawScript<0x3C, 16, 8>()
	.Pairs({
		{ 0x0103, 0x01 },
		{ 0x0100, 0x00 },
		{ 0x3008, 0x82 },
		{ 0x3103, 0x11 },
		{ 0x3017, 0xFF }
	})
	.Delay(10)
	.Pairs({
		{ 0x3018, 0xFF },
		{ 0x3034, 0x1A },
		{ 0x3035, 0x21 },
		{ 0x3036, 0x69 },
		{ 0x3037, 0x13 }
	})
	.Build();


void Measure() {
	SizeBus bus;
	TouchStubs(bus);
	RegisterFailure failure = RunScript<OpsOf(Script), UsesImageOf(Script)>(Script.Bytes(), RefOf(bus), RegisterImageView{});
	(void)failure;
}
