// expect: endpoint 0 belongs to the control pipe
#include <Protocols/Usb/Class/Cdc/UsbCdcAcmBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using Usb = UsbDescriptors<[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbCdcAcmBuilder().NotificationIn(0x83).BulkIn(0x80).BulkOut(0x02)));
}>;

static_assert(Usb::Device.size() == 18);
