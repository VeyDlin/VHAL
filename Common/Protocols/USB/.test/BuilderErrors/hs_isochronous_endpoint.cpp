// expect: USB: isochronous endpoints have no high-speed form yet
#include <Protocols/USB/Class/Audio/USBAudioBuilder.h>
#include <Protocols/USB/Descriptor/Builder/USBDescriptors.h>

using Usb = USBDescriptors<+[] {
	return USBDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("VHAL")
		.Product("Audio")
		.SerialNumber("1")
		.HighSpeed()
		.Configuration(USBConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(USBAudioBuilder()
				.Microphone(1)
				.MicrophoneRate(16000)
				.MicrophoneAddress(0x81)));
}>;

static_assert(Usb::Device.size() == 18);
