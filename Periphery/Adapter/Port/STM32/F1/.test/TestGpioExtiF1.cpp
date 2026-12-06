#include <VHAL.h>
#include <Stm32F1GpioSim.h>
#include <Adapter/Port/STM32/F1/GPIOAdapterF1.h>
#include <GpioExtiScenarios.h>


// Host tests for the F1 GPIO EXTI gate. The scenarios are shared with the G0, G4 and F4 gates.


int main() {
	return GpioExtiScenarios::RunGpioExtiScenarios<GPIOAdapterF1>("F1");
}
