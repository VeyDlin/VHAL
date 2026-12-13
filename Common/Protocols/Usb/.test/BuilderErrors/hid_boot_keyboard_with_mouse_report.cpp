// expect: a boot keyboard sends an 8-byte input report without a report ID
#include <Protocols/Usb/Class/Hid/UsbHidBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using MouseReport = UsbHidReportDescriptor<+[] { return UsbHidReportBuilder::BootMouse(); }>;

using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("Sim")
		.Product("Hid")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbHidBuilder().BootKeyboard().Report(MouseReport::Info).In(0x81)));
}>;

static_assert(Usb::Device.size() == 18);
