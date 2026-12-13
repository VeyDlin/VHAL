// expect: too many run-time strings in one configuration
#include "../RuntimeStringFunction.h"
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>

using Usb = UsbDescriptors<[] {
	return UsbDeviceBuilder()
		.VendorId(0x1209)
		.ProductId(0x0001)
		.DeviceRelease(0x0100)
		.Manufacturer("VHAL")
		.Product("USB")
		.SerialNumber("1")
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(RuntimeStringFunction<3, 1>())
			.Function(RuntimeStringFunction<3, 2>()));
}>;

static_assert(Usb::Device.size() == 18);
