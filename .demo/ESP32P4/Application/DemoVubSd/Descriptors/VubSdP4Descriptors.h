#pragma once
#include <DemoProducts.h>
#include <Protocols/Usb/Class/Vendor/UsbVendorBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbConfigurationBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/Usb/Descriptor/MsOs20/UsbMsOs20DescriptorSet.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorComposition.h>


// The VUB demo device on the ESP32-P4: one vendor bulk interface with WinUSB (interface 0). There is no CDC-ACM console, because the
// console is the chip's USB Serial/JTAG on the other Type-C connector. The builder numbers the vendor endpoints in the order of the
// function, so the bulk IN endpoint is 0x81 and the bulk OUT endpoint is 0x01, as DemoProducts.h names them.
//
// The OTG HS core has 8 endpoints, numbers 0 to 7 (UsbDwc2P4Limits.h, EndpointCount), so the limit of the highest endpoint number is 7.
//
// The string indexes are: manufacturer 1, product 2, the serial number 3 (filled in at run time) and the function name 4.
//
// HighSpeed() adds the high-speed forms: the configuration with 512-byte bulk endpoints, the other-speed form and the device qualifier. The
// port answers with them when the host enumerates the device at high speed, and with the full-speed forms otherwise, so the same device works
// on a full-speed hub.
inline constexpr UsbDeviceBuilder BuildVubSdP4Usb() {
	return UsbDeviceBuilder()
		.VendorId(DemoProducts::VendorId)
		.ProductId(DemoProducts::P4StorageProductId)
		.DeviceRelease(DemoProducts::DeviceRelease)
		.Manufacturer("VHAL")
		.Product("VUB Demo SD")
		.SerialNumberAtRuntime()
		.MsOs20VendorCode(DemoProducts::P4StorageMsOs20VendorCode)
		.EndpointNumberLimit(7)
		.HighSpeed()
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbVendorBuilder()
				.Name("Vendor bulk")
				.BulkIn(DemoProducts::P4StorageVendorBulkInAddress)
				.BulkOut(DemoProducts::P4StorageVendorBulkOutAddress)
				.WinUsb(DemoProducts::P4StorageInterfaceGuid)));
}


using VubSdP4Usb = UsbDescriptors<&BuildVubSdP4Usb>;


// Offsets in the configuration: the header is 9 bytes, then the vendor function. The interface descriptor is 9 bytes at 9 (number at 11),
// bulk IN is 7 bytes at 18 (address at 20, size at 22), and bulk OUT is 7 bytes at 25 (address at 27, size at 29). The configuration is
// 32 bytes.
static_assert(UsbDescriptorRead16(VubSdP4Usb::Device, 8) == DemoProducts::VendorId, "idVendor must be DemoProducts::VendorId");
static_assert(UsbDescriptorRead16(VubSdP4Usb::Device, 10) == DemoProducts::P4StorageProductId, "idProduct must be DemoProducts::P4StorageProductId");
static_assert(UsbDescriptorRead16(VubSdP4Usb::Device, 12) == DemoProducts::DeviceRelease, "bcdDevice must be DemoProducts::DeviceRelease");
static_assert(UsbDescriptorRead16(VubSdP4Usb::Configuration, 2) == 32, "the configuration is 32 bytes");
static_assert(VubSdP4Usb::Configuration[4] == 1, "the configuration has one interface");
static_assert(
	VubSdP4Usb::Configuration[11] == DemoProducts::P4StorageVendorBulkInterface,
	"the vendor bulk interface is DemoProducts::P4StorageVendorBulkInterface"
);
static_assert(
	VubSdP4Usb::Configuration[20] == DemoProducts::P4StorageVendorBulkInAddress,
	"the vendor bulk IN endpoint is DemoProducts::P4StorageVendorBulkInAddress"
);
static_assert(UsbDescriptorRead16(VubSdP4Usb::Configuration, 22) == 64, "the vendor bulk IN packet size is 64");
static_assert(
	VubSdP4Usb::Configuration[27] == DemoProducts::P4StorageVendorBulkOutAddress,
	"the vendor bulk OUT endpoint is DemoProducts::P4StorageVendorBulkOutAddress"
);
static_assert(UsbDescriptorRead16(VubSdP4Usb::Configuration, 29) == 64, "the vendor bulk OUT packet size is 64");

// The high-speed configuration has the same layout as the full-speed one, with 512-byte bulk endpoints at the same offsets. The device
// qualifier is 10 bytes, and its descriptor type is 6 (USB 2.0 section 9.6.2).
static_assert(UsbDescriptorRead16(VubSdP4Usb::HighSpeedConfiguration, 2) == 32, "the high-speed configuration is 32 bytes");
static_assert(
	VubSdP4Usb::HighSpeedConfiguration[20] == DemoProducts::P4StorageVendorBulkInAddress,
	"the high-speed vendor bulk IN endpoint is DemoProducts::P4StorageVendorBulkInAddress"
);
static_assert(UsbDescriptorRead16(VubSdP4Usb::HighSpeedConfiguration, 22) == 512, "the high-speed vendor bulk IN packet size is 512");
static_assert(
	VubSdP4Usb::HighSpeedConfiguration[27] == DemoProducts::P4StorageVendorBulkOutAddress,
	"the high-speed vendor bulk OUT endpoint is DemoProducts::P4StorageVendorBulkOutAddress"
);
static_assert(UsbDescriptorRead16(VubSdP4Usb::HighSpeedConfiguration, 29) == 512, "the high-speed vendor bulk OUT packet size is 512");
static_assert(VubSdP4Usb::DeviceQualifier.size() == usbDeviceQualifierBytes, "the device qualifier is built with HighSpeed()");
static_assert(VubSdP4Usb::DeviceQualifier[1] == 6, "the device qualifier has descriptor type 6");

// The MS OS 2.0 vendor code is in the BOS, at 5 + 20 + 6 = 31, as in the F4 demo. The vendor interface's WinUSB binding is the one request
// of the set, answered with wIndex 7.
static_assert(VubSdP4Usb::BosDescriptor[31] == DemoProducts::P4StorageMsOs20VendorCode, "the BOS must carry the MS OS 2.0 vendor code");
static_assert(VubSdP4Usb::VendorRequests.size() == 1, "one vendor request, the MS OS 2.0 descriptor");
static_assert(
	VubSdP4Usb::VendorRequests[0].request == DemoProducts::P4StorageMsOs20VendorCode,
	"the vendor request must be the MS OS 2.0 vendor code"
);
static_assert(VubSdP4Usb::VendorRequests[0].index == usbMsOs20DescriptorIndex, "the MS OS 2.0 descriptor is requested with wIndex 7");
static_assert(
	UsbDeviceClassMatchesConfiguration(VubSdP4Usb::Device, VubSdP4Usb::Configuration),
	"device class must match the configuration"
);
static_assert(UsbDeviceSupportsBos(VubSdP4Usb::Device), "a BOS needs bcdUSB 2.01 or later");
