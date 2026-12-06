// Size probe of the F1 I2S adapter: one translation unit for the Cortex-M3 of the F103 high-density part, with the CMSIS headers of
// the part. The device header comes first, so the SPI_I2S_SUPPORT macro and the SPI2 and SPI3 instances are known when Platform.h
// and the adapter are read. The probe calls the members of the adapter, so the code of the port is in the object. The size tool
// prints its text and its data and bss, which is the RAM the adapter takes.
#include <stm32f1xx.h>
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/I2SAdapterF1.h>


namespace {


I2SAdapterF1 i2s2(SPI2, 72000000);
I2SAdapterF1 i2s3(SPI3, 72000000);


}


ResultStatus SizeI2sF1Probe() {
	I2SAdapterF1::Parameters parameters;
	parameters.mode = I2SAdapterF1::Mode::Master;
	parameters.sampleRateHz = 48000;
	ResultStatus status = i2s2.SetParameters(parameters);

	parameters.mode = I2SAdapterF1::Mode::Slave;
	parameters.standard = I2SAdapterF1::Standard::MSB;
	status = i2s3.SetParameters(parameters);

	uint16 samples[4] = { 0x100, 0x200, 0x300, 0x400 };
	status = i2s2.Transmit(samples, 4);
	status = i2s2.TransmitAsync(samples, 4);
	status = i2s2.TransmitCircular(samples, 4);
	status = i2s2.StopTransmit();
	status = i2s3.Receive(samples, 4);
	status = i2s3.ReceiveAsync(samples, 4);
	status = i2s3.StopReceive();
	i2s2.IrqHandler();
	i2s3.SetOnInterrupt(nullptr);
	i2s3.SetOnError(nullptr);

	return status;
}
