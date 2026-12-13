// expect: endpoint 0 belongs to the control pipe
#include <Protocols/Usb/Class/Cdc/UsbCdcNcmBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using Usb = UsbDescriptors<[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0002)
		.DeviceRelease(0x0100)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbCdcNcmBuilder().NotificationIn(0x83).BulkIn(0x81).BulkOut(0x00)));
}>;

static_assert(Usb::Device.size() == 18);
