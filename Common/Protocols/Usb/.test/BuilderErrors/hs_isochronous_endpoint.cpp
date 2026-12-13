// expect: USB: isochronous endpoints have no high-speed form yet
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
		.HighSpeed()
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbAudioBuilder()
				.Microphone(1)
				.MicrophoneRate(16000)
				.MicrophoneAddress(0x81)));
}>;

static_assert(Usb::Device.size() == 18);
