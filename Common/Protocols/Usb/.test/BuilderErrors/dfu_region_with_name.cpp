// expect: Name() and Region() are not both given
#include <Protocols/Usb/Class/Dfu/UsbDfuBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>


using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0002)
		.DeviceRelease(0x0100)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbDfuBuilder()
				.Mode()
				.CanDnload()
				.TransferSize(64)
				.Name("Flash")
				.Region("Config")));
}>;

static_assert(Usb::Device.size() == 18);
