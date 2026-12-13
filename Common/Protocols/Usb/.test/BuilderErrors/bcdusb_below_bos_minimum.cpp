// expect: a device with a BOS has bcdUsb 0x0201 or later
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
		.UsbVersion(0x0200)
		.MsOs20VendorCode(0x42)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbVendorBuilder().BulkIn(0x81).BulkOut(0x02).WinUsb()));
}>;

static_assert(Usb::Device.size() == 18);
