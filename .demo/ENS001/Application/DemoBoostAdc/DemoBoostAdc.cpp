#include "DemoBoostAdc.h"


namespace DemoBoostAdc {

void Run() {
	// Configure ADC pin as analog input (GPIO21 = ADC channel 1)
	AGpio::AnalogInit(AGpio::AnalogParameters{
		.port = CMSDK_GPIO,
		.pin = Pin::Adc1
	});

	// Configure Boost: 11V output
	Bsp::boost.SetParameters(BoostAdapter001::Parameters{
		.voltage = BoostAdapter001::VoltageSelect::V11
	});
	Bsp::boost.Enable();

	// Wait for boost to stabilize
	System::DelayMs(50);

	// Configure ADC
	Bsp::adc.SetParameters(AAdc::Parameters{
		.resolution = AAdc::Resolution::B12
	});
	Bsp::adc.ConfigRegularGroup({}, { AAdc::RegularChannel{ .channel = 1 } });

	// Read ADC in a loop
	uint16 adcValue = 0;
	while (true) {
		if (Bsp::adc.ReadArray(&adcValue) == ResultStatus::ok) {
			// adcValue contains 12-bit ADC result (0..4095)
			// Use UART to print if available, or just toggle LED as heartbeat
		}
		System::DelayMs(100);
	}
}

}
