// expect: endpoint address bits 6..4 are reserved
#include <Protocols/Usb/Class/Vendor/UsbVendorBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using Usb = UsbDescriptors<[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("VHAL")
		.Product("USB")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbVendorBuilder().BulkIn(0x91).BulkOut(0x02)));
}>;

static_assert(Usb::Device.size() == 18);
