// expect: Region() is for a DFU mode interface
#include <Protocols/Usb/Class/Dfu/UsbDfuBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>


using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0003)
		.DeviceRelease(0x0100)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbDfuBuilder()
				.Runtime()
				.DetachTimeoutMs(100)
				.TransferSize(64)
				.Region("Flash")));
}>;

static_assert(Usb::Device.size() == 18);
