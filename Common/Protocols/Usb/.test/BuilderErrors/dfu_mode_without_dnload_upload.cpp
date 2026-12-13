// expect: a DFU mode interface downloads or uploads
#include <Protocols/Usb/Class/Dfu/UsbDfuBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>


using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("Sim")
		.Product("Dfu")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbDfuBuilder()
				.Mode()
				.DetachTimeoutMs(100)
				.TransferSize(64))));
}>;

static_assert(Usb::Device.size() == 18);
