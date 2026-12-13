// expect: alternate settings are listed in ascending order
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include "AlternateFunction.h"


using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(AlternateFunction<true, 2, 1>()));
}>;

static_assert(Usb::Device.size() == 18);
