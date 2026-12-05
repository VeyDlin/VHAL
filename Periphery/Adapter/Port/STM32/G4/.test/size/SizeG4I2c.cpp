// Size probe of the STM32 G4 I2C v2 adapter: one translation unit for the Cortex-M4 of the G431, with the CMSIS and LL headers of the
// part. The probe calls each public member. The virtual table keeps every override, so the object holds the master code as well as
// the slave code: a slave-only user pays for the master bodies the table forces.
#include <stm32g4xx.h>
#include <Adapter/Port/STM32/G4/I2CAdapterG4.h>


namespace {


I2CAdapterG4 adapter(I2C1, 16000000);
uint8 buffer[16] = {};


}


ResultStatus SizeG4I2cProbe() {
	I2CAdapterG4::Parameters parameters;
	ResultStatus status = adapter.SetParameters(parameters);
	adapter.SetTimeout(100);
	status = adapter.CheckDevice(0x50, 2);
	status = adapter.CheckDeviceAsync(0x50, 2);
	static_cast<void>(adapter.Scan(buffer, 16));
	static_cast<void>(adapter.ScanAsync(buffer, 16));
	status = adapter.WriteByteArray(0x50, 0x0010, 2, buffer, 16);
	status = adapter.ReadByteArray(0x50, 0x0010, 2, buffer, 16);
	status = adapter.WriteByteArrayAsync(0x50, 0x0010, 2, buffer, 16);
	status = adapter.ReadByteArrayAsync(0x50, 0x0010, 2, buffer, 16);
	status = adapter.Await();
	adapter.IrqEventHandler();
	adapter.IrqErrorHandler();
	return status;
}
