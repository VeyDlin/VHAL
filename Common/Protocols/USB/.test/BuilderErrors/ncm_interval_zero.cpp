// expect: IntervalMs is 1 to 255 ms
#include <Protocols/USB/Class/CDC/USBCdcNcmBuilder.h>
#include <Protocols/USB/Descriptor/Builder/USBDescriptors.h>

using Usb = USBDescriptors<[] {
	return USBDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0002)
		.DeviceRelease(0x0100)
		.Configuration(USBConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(USBCdcNcmBuilder().IntervalMs(0)));
}>;

static_assert(Usb::Device.size() == 18);
