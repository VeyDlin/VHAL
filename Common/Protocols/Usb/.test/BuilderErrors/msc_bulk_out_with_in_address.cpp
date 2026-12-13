// expect: BulkOut needs an OUT address (bit 7 clear)
#include <Protocols/Usb/Class/Msc/UsbMscBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("Sim")
		.Product("Mass storage")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbMscBuilder().BulkOut(0x82)));
}>;

static_assert(Usb::Device.size() == 18);
