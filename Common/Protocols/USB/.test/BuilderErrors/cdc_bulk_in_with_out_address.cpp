// expect: BulkIn needs an IN address
#include <Protocols/USB/Class/CDC/USBCdcAcmBuilder.h>
#include <Protocols/USB/Descriptor/Builder/USBDescriptors.h>

using Usb = USBDescriptors<[] {
	return USBDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Configuration(USBConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(USBCdcAcmBuilder().NotificationIn(0x83).BulkIn(0x02).BulkOut(0x03)));
}>;

static_assert(Usb::Device.size() == 18);
