// expect: an alternate setting follows its alternate 0 directly
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include "AlternateFunction.h"


using Usb = UsbDescriptors<+[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(AlternateFunction<false, 1>()));
}>;

static_assert(Usb::Device.size() == 18);
