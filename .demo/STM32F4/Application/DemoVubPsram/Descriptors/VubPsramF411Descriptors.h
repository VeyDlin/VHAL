#pragma once
#include <DemoProducts.h>
#include <Protocols/Usb/Class/Cdc/UsbCdcAcmBuilder.h>
#include <Protocols/Usb/Class/Vendor/UsbVendorBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbConfigurationBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/Usb/Descriptor/MsOs20/UsbMsOs20DescriptorSet.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorComposition.h>


// The VUB demo device on the STM32F411: a CDC-ACM console (interfaces 0 and 1) and a vendor bulk interface with WinUSB (interface 2). The
// builder numbers the CDC endpoints in order (notification IN 0x81, bulk IN 0x82, bulk OUT 0x03), and the vendor endpoints are given:
// bulk IN 0x83 and bulk OUT 0x02. The OTG FS block has three endpoint numbers beside endpoint 0, so the limit is 3, and the vendor OUT
// number 2 and IN number 3 are numbers the CDC endpoints do not use in that direction.
//
// The string indexes are: manufacturer 1, product 2, the serial number 3 (filled in at run time) and the function names 4 to 5.
inline constexpr UsbDeviceBuilder BuildVubPsramF411Usb() {
	return UsbDeviceBuilder()
		.VendorId(DemoProducts::VendorId)
		.ProductId(DemoProducts::VubPsramF411ProductId)
		.DeviceRelease(DemoProducts::DeviceRelease)
		.Manufacturer("VHAL")
		.Product("VUB Demo PSRAM")
		.SerialNumberAtRuntime()
		.MsOs20VendorCode(DemoProducts::VubPsramF411MsOs20VendorCode)
		.EndpointNumberLimit(3)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbCdcAcmBuilder()
				.Name("Console"))
			.Function(UsbVendorBuilder()
				.Name("Vendor bulk")
				.BulkIn(DemoProducts::VubPsramF411VendorBulkInAddress)
				.BulkOut(DemoProducts::VubPsramF411VendorBulkOutAddress)
				.WinUsb(DemoProducts::VubPsramF411InterfaceGuid)));
}


using VubPsramF411Usb = UsbDescriptors<&BuildVubPsramF411Usb>;


// Offsets in the configuration: the header is 9 bytes, then the functions in order. CDC-ACM: interface association 9, communication
// interface 17 (number at 19), notification endpoint 45 (address at 47), data interface 52 (number at 54), bulk IN 61 (address at 63,
// size at 65), bulk OUT 68 (address at 70, size at 72). Vendor bulk: interface 75 (number at 77), bulk IN 84 (address at 86, size at 88),
// bulk OUT 91 (address at 93, size at 95). The configuration is 98 bytes.
static_assert(UsbDescriptorRead16(VubPsramF411Usb::Device, 8) == DemoProducts::VendorId, "idVendor must be DemoProducts::VendorId");
static_assert(
	UsbDescriptorRead16(VubPsramF411Usb::Device, 10) == DemoProducts::VubPsramF411ProductId,
	"idProduct must be DemoProducts::VubPsramF411ProductId"
);
static_assert(
	UsbDescriptorRead16(VubPsramF411Usb::Device, 12) == DemoProducts::DeviceRelease,
	"bcdDevice must be DemoProducts::DeviceRelease"
);
static_assert(UsbDescriptorRead16(VubPsramF411Usb::Configuration, 2) == 98, "the configuration is 98 bytes");
static_assert(VubPsramF411Usb::Configuration[4] == 3, "the configuration has three interfaces");
static_assert(VubPsramF411Usb::Configuration[19] == 0, "the CDC communication interface is 0");
static_assert(VubPsramF411Usb::Configuration[47] == 0x81, "the CDC notification endpoint is 0x81");
static_assert(VubPsramF411Usb::Configuration[54] == 1, "the CDC data interface is 1");
static_assert(VubPsramF411Usb::Configuration[63] == 0x82, "the CDC bulk IN endpoint is 0x82");
static_assert(UsbDescriptorRead16(VubPsramF411Usb::Configuration, 65) == 64, "the CDC bulk IN packet size is 64");
static_assert(VubPsramF411Usb::Configuration[70] == 0x03, "the CDC bulk OUT endpoint is 0x03");
static_assert(UsbDescriptorRead16(VubPsramF411Usb::Configuration, 72) == 64, "the CDC bulk OUT packet size is 64");

static_assert(
	VubPsramF411Usb::Configuration[77] == DemoProducts::VubPsramF411VendorBulkInterface,
	"the vendor bulk interface is DemoProducts::VubPsramF411VendorBulkInterface"
);
static_assert(
	VubPsramF411Usb::Configuration[86] == DemoProducts::VubPsramF411VendorBulkInAddress,
	"the vendor bulk IN endpoint is DemoProducts::VubPsramF411VendorBulkInAddress"
);
static_assert(
	VubPsramF411Usb::Configuration[93] == DemoProducts::VubPsramF411VendorBulkOutAddress,
	"the vendor bulk OUT endpoint is DemoProducts::VubPsramF411VendorBulkOutAddress"
);
static_assert(UsbDescriptorRead16(VubPsramF411Usb::Configuration, 88) == 64, "the vendor bulk IN packet size is 64");
static_assert(UsbDescriptorRead16(VubPsramF411Usb::Configuration, 95) == 64, "the vendor bulk OUT packet size is 64");

// The MS OS 2.0 vendor code is in the BOS, at 5 + 20 + 6 = 31. The vendor bulk interface's WinUSB binding is the one request of the set,
// answered with wIndex 7.
static_assert(VubPsramF411Usb::BosDescriptor[31] == DemoProducts::VubPsramF411MsOs20VendorCode, "the BOS must carry the MS OS 2.0 vendor code");
static_assert(VubPsramF411Usb::VendorRequests.size() == 1, "one vendor request, the MS OS 2.0 descriptor");
static_assert(
	VubPsramF411Usb::VendorRequests[0].request == DemoProducts::VubPsramF411MsOs20VendorCode,
	"the vendor request must be the MS OS 2.0 vendor code"
);
static_assert(VubPsramF411Usb::VendorRequests[0].index == usbMsOs20DescriptorIndex, "the MS OS 2.0 descriptor is requested with wIndex 7");
static_assert(
	UsbDeviceClassMatchesConfiguration(VubPsramF411Usb::Device, VubPsramF411Usb::Configuration),
	"device class must match the configuration"
);
static_assert(UsbDeviceSupportsBos(VubPsramF411Usb::Device), "a BOS needs bcdUSB 2.01 or later");
