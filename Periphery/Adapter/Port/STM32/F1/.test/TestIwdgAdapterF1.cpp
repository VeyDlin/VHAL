#include <VHAL.h>
#include <Stm32F1IwdgSim.h>
#include <Adapter/Port/STM32/F1/IWdgAdapterF1.h>
#include "IwdgAdapterScenarios.h"


// Host tests of the F1 IWDG adapter. The scenarios are shared with the F4 adapter, and the register model is shared as well.


int main() {
	return IwdgAdapterScenarios::RunIwdgScenarios<IWdgAdapterF1>("F1");
}
