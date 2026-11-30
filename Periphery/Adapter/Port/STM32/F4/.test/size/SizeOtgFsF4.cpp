// Size probe of the F4 OTG FS adapter: one translation unit for the Cortex-M4 of the F411, with the CMSIS headers of the part. The
// probe calls each member of the adapter, so the code of the port is in the object. The family constants are checked against the
// limits header, and the host tests check the simulator family against the same header.
#include <stm32f4xx.h>
#include <Adapter/Port/STM32/F4/USBDeviceAdapterF4.h>


static_assert(USBDwc2FamilyF4::EndpointCount == USBDwc2F4Limits::EndpointCount, "the F4 endpoint count differs from the limits");
static_assert(USBDwc2FamilyF4::FifoWords == USBDwc2F4Limits::FifoWords, "the F4 FIFO size differs from the limits");
static_assert(USBDwc2FamilyF4::RxFifoWords == USBDwc2F4Limits::RxFifoWords, "the F4 receive FIFO size differs from the limits");


namespace {


USBDeviceAdapterF4 adapter;
uint8 packet[64] = {};


}


ResultStatus SizeOtgFsF4Probe() {
	USBDeviceAdapter::Parameters parameters;
	parameters.startOfFrameEvents = true;
	ResultStatus status = adapter.SetParameters(parameters);
	status = adapter.SetHighestEndpointNumber(3);
	status = adapter.Connect();
	USBDeviceAdapter::EndpointConfig config;
	config.address = 0x81;
	config.type = USBEndpointType::Bulk;
	config.maxPacketSize = 64;
	status = adapter.OpenEndpoint(config);
	status = adapter.StartInTransfer(0x81, std::span<const uint8>(packet, 64), true);
	status = adapter.StartOutTransfer(0x01, std::span<uint8>(packet, 64));
	status = adapter.Stall(0x81);
	status = adapter.ClearStall(0x81);
	status = adapter.RemoteWakeup();
	status = adapter.SetAddress(5);
	adapter.TickHandler();
	adapter.IrqHandler();
	adapter.CloseEndpoint(0x81);
	adapter.CloseAllEndpoints();
	status = adapter.Disconnect();
	return status;
}
