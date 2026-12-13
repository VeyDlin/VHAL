// expect: a HID interface needs a report descriptor
#include <Protocols/Usb/Class/Hid/UsbHidBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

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
			.Function(UsbHidBuilder().BootKeyboard().In(0x81)));
}>;

static_assert(Usb::Device.size() == 18);
