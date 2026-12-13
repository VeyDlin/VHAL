// expect: a USB-MIDI function has 1 to 16 cables
#include <Protocols/Usb/Class/Midi/UsbMidiBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("VHAL")
		.Product("MIDI")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbMidiBuilder()
				.Cables(17)
				.BulkOut(0x01)
				.BulkIn(0x81)));
}>;

static_assert(Usb::Device.size() == 18);
