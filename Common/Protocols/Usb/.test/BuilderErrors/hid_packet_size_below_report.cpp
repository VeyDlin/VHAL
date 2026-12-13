// expect: the packet size holds the largest input report
#include <Protocols/Usb/Class/Hid/UsbHidBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using KeyboardReport = UsbHidReportDescriptor<+[] { return UsbHidReportBuilder::BootKeyboard(); }>;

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
			.Function(UsbHidBuilder().BootKeyboard().Report(KeyboardReport::Info).PacketSize(4).In(0x81)));
}>;

static_assert(Usb::Device.size() == 18);
