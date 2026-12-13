#pragma once
#include <Bsp.h>
// #include "DemoBlink/DemoBlink.h"
// #include "DemoUart/DemoUart.h"
// #include "DemoWaveGen/DemoWaveGen.h"
// #include "DemoBoostAdc/DemoBoostAdc.h"
#include "DemoStim/DemoStim.h"
#include "DemoStim/Modes/AnxietyModes.h"


class Application {
public:
	static void Init() {
		// Uncomment the desired demo:
		// DemoBlink::Run();
		// DemoUart::Run();
		// DemoWaveGen::Run();
		// DemoBoostAdc::Run();
		DemoStim::Run(StimModes::Anxiety::HrvOptimal);

		while (true);
	}
};
