#include <VHAL.h>
#include <Stm32F4IwdgSim.h>
#include <Adapter/Port/STM32/F4/IWDGAdapterF4.h>
#include "IwdgAdapterScenarios.h"


// Host tests of the F4 IWDG adapter. The scenarios are shared with the F1 adapter, and the register model is shared as well.


int main() {
	return IwdgAdapterScenarios::RunIwdgScenarios<IWDGAdapterF4>("F4");
}
