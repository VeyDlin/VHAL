// Size probe of the F1 USB device adapter: one translation unit for the Cortex-M3 of the F103 medium density part, with the CMSIS
// headers of the part. The probe calls the members of the adapter, so the code of the port is in the object. The size tool
// prints its text and its data and bss, which is the RAM the adapter takes.
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/USBDeviceAdapterF1.h>


namespace {


uint8 sizeProbeBuffer[64] = {};


}


ResultStatus SizeUsbF1Probe() {
	AUSB usb;
	USBDeviceAdapter::Parameters parameters;
	ResultStatus status = usb.SetParameters(parameters);

	USBDeviceAdapter::EndpointConfig config;
	config.address = 0x81;
	config.maxPacketSize = 64;
	status = usb.OpenEndpoint(config);
	status = usb.StartInTransfer(0x81, std::span<const uint8>(sizeProbeBuffer, 64), false);
	status = usb.StartOutTransfer(0x01, std::span<uint8>(sizeProbeBuffer, 64));
	status = usb.Connect();
	status = usb.SetAddress(5);
	status = usb.RemoteWakeup();
	usb.IrqHandler();
	static_cast<void>(usb.GetFrameNumber());
	status = usb.CloseEndpoint(0x81);
	status = usb.Disconnect();

	return status;
}
