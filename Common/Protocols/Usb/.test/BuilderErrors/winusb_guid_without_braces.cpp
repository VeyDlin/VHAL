// expect: a WinUSB GUID is {XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX} in braces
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
		.MsOs20VendorCode(0x42)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbVendorBuilder().BulkIn(0x81).BulkOut(0x02).WinUsb("9CFFEE21-8C31-4DD2-ACB1-38A9CEB05DA4")));
}>;

static_assert(Usb::Device.size() == 18);
