// expect: a path has 1 or 2 channels
#include <Protocols/Usb/Class/Audio/UsbAudioBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("VHAL")
		.Product("Audio")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbAudioBuilder()
				.Microphone(3)
				.MicrophoneAddress(0x81)));
}>;

static_assert(Usb::Device.size() == 18);
