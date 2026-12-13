// Size probe of the F1 DAC adapter: one translation unit for the Cortex-M3 of the F103 high-density part, with the CMSIS headers of
// the part. The device header comes first, so the DAC and TIM8 macros are known when Platform.h and the adapter are read. The
// probe calls the members of the adapter, so the code of the port is in the object. The size tool prints its text and its data
// and bss, which is the RAM the adapter takes.
#include <stm32f1xx.h>
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/DacAdapterF1.h>


namespace {


DacAdapterF1 dac1(DAC, 1);
DacAdapterF1 dac2(DAC, 2);
ADma dma(DMA2, 3);


}


ResultStatus SizeDacF1Probe() {
	DacAdapterF1::Parameters parameters;
	parameters.triggerSource = DacAdapterF1::TriggerSource::Timer8Trigger;
	parameters.outputBuffer = DacAdapterF1::OutputBuffer::Disable;
	dac1.SetParameters(parameters);

	parameters.triggerSource = DacAdapterF1::TriggerSource::Software;
	parameters.outputBuffer = DacAdapterF1::OutputBuffer::Enable;
	dac2.SetParameters(parameters);

	ResultStatus status = dac1.Write(0x800);
	status = dac1.Enable();
	status = dac1.Disable();
	dac1.EnableTrigger();
	dac1.DisableTrigger();
	dac1.EnableDmaRequest();
	dac1.DisableDmaRequest();
	dac1.IrqHandler();

	ADma::Parameters dmaParameters;
	dmaParameters.peripheral = ADma::Peripheral::DacChannel1;
	dmaParameters.direction = ADma::Direction::MemoryToPeripheral;
	dmaParameters.addressMode = ADma::AddressMode::IncrementingToFixed;
	dmaParameters.circularMode = true;
	dmaParameters.dataWidth = ADma::DataWidth::B16;
	status = dma.SetParameters(dmaParameters);
	dac1.SetDma(&dma);

	uint16 samples[4] = { 0x100, 0x200, 0x300, 0x400 };
	status = dac1.WriteContinuous(samples, 4);
	status = dac1.StopDma();
	dac1.SetOnError(nullptr);

	return status;
}
