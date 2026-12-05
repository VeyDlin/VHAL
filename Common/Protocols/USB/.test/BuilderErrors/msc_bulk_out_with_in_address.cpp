// expect: BulkOut needs an OUT address (bit 7 clear)
#include <Protocols/USB/Class/MSC/USBMscBuilder.h>
#include <Protocols/USB/Descriptor/Builder/USBDescriptors.h>

using Usb = USBDescriptors<+[] {
	return USBDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("Sim")
		.Product("Mass storage")
		.SerialNumber("1")
		.Configuration(USBConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(USBMscBuilder().BulkOut(0x82)));
}>;

static_assert(Usb::Device.size() == 18);
