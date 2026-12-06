// Size probe of the F1 ADC adapter: one translation unit for the Cortex-M3 of the F103 medium density part, with the CMSIS
// headers of the part. The probe calls the members of the adapter, so the code of the port is in the object. The size tool
// prints its text and its data and bss, which is the RAM the adapter takes.
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/ADCAdapterF1.h>


namespace {


ADCAdapterF1 adc(ADC1);


}


ResultStatus SizeAdcF1Probe() {
	ADCAdapterF1::Parameters parameters;
	parameters.scanMode = ADCAdapterF1::ScanMode::Enable;
	parameters.dataAlignment = ADCAdapterF1::DataAlignment::Right;
	ResultStatus status = adc.SetParameters(parameters);

	ADCAdapterF1::RegularParameters regular;
	regular.triggerSource = ADCAdapterF1::TriggerSource::Software;
	status = adc.ConfigRegularGroup(regular, { { 3, 1000 }, { 5, 0 } });

	ADCAdapterF1::InjectedParameters injected;
	injected.triggerSource = ADCAdapterF1::InjectedTriggerSource::Software;
	status = adc.ConfigInjectedGroup(injected, { { 2, 0 } });

	status = adc.Calibration();

	ADCAdapterF1::WatchdogParameters watchdog;
	watchdog.channel = 5;
	watchdog.low = 100;
	watchdog.high = 3000;
	status = adc.SetWatchdog(watchdog);
	status = adc.DisableWatchdog(1);

	status = adc.StartInjected();
	status = adc.SetSamplingEvent(false);

	uint16 value = 0;
	status = adc.ReadArray<uint16>(&value, 1);
	status = adc.ReadArrayAsync<uint16>(&value, 1);
	adc.IrqHandler();
	adc.AbortAll();

	return status;
}
