// expect: a sample rate is listed once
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
				.Speaker(2)
				.SpeakerRate(48000)
				.SpeakerRate(48000)
				.SpeakerAddress(0x02)));
}>;

static_assert(Usb::Device.size() == 18);
