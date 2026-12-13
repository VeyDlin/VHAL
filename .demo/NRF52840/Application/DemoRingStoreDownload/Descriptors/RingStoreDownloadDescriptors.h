#pragma once
#include <DemoProducts.h>
#include <DownloadProtocol.h>
#include <Protocols/Usb/Class/Vendor/UsbVendorBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbConfigurationBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/Usb/Descriptor/MsOs20/UsbMsOs20DescriptorSet.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorComposition.h>


// The descriptors of the ring store download device: one vendor bulk function with WinUSB, so Windows binds the driver with no install. The
// identities come from DemoProducts.h. The order of the calls sets the string indexes: manufacturer 1, product 2, the serial number 3
// and the interface name 4. The serial number string is filled in at run time from the nRF52840's device ID (DemoRingStoreDownload.cpp).
using RingStoreDownloadUsb = UsbDescriptors<[] {
	return UsbDeviceBuilder()
		.VendorId(DemoProducts::VendorId)
		.ProductId(DemoProducts::RingStoreDownloadProductId)
		.DeviceRelease(DemoProducts::DeviceRelease)
		.Manufacturer("VHAL")
		.Product("Ring Store Download")
		.SerialNumberAtRuntime()
		.MsOs20VendorCode(DemoProducts::RingStoreDownloadMsOs20VendorCode)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbVendorBuilder()
				.Name("Vendor bulk")
				.BulkIn(DemoProducts::RingStoreDownloadBulkInAddress)
				.BulkOut(DemoProducts::RingStoreDownloadBulkOutAddress)
				.WinUsb(DemoProducts::RingStoreDownloadInterfaceGuid)));
}>;


// ringstore finds the device by these values, and the host's requests are answered from these bytes. The asserts read the bytes the
// core will serve, so a value written at the wrong offset fails the build instead of the PC tool.
// Offsets: device descriptor idVendor 8, idProduct 10, bcdDevice 12. Configuration: interface number 9 + 2, bulk IN address 18 + 2 and
// wMaxPacketSize 18 + 4, bulk OUT address 25 + 2 and wMaxPacketSize 25 + 4.
static_assert(UsbDescriptorRead16(RingStoreDownloadUsb::Device, 8) == DemoProducts::VendorId, "idVendor must be DemoProducts::VendorId");
static_assert(UsbDescriptorRead16(RingStoreDownloadUsb::Device, 10) == DemoProducts::RingStoreDownloadProductId, "idProduct must be the ring store download PID");
static_assert(UsbDescriptorRead16(RingStoreDownloadUsb::Device, 12) == DemoProducts::DeviceRelease, "bcdDevice must be DemoProducts::DeviceRelease");
static_assert(RingStoreDownloadUsb::Configuration[11] == DemoProducts::RingStoreDownloadVendorBulkInterface, "the vendor interface must be interface 0");
static_assert(RingStoreDownloadUsb::Configuration[20] == DemoProducts::RingStoreDownloadBulkInAddress, "the bulk IN endpoint must be 0x81");
static_assert(RingStoreDownloadUsb::Configuration[27] == DemoProducts::RingStoreDownloadBulkOutAddress, "the bulk OUT endpoint must be 0x02");
static_assert(UsbDescriptorRead16(RingStoreDownloadUsb::Configuration, 22) == RingStoreDownloadProtocol::BulkPacketSize, "bulk IN packet size must be 64");
static_assert(UsbDescriptorRead16(RingStoreDownloadUsb::Configuration, 29) == RingStoreDownloadProtocol::BulkPacketSize, "bulk OUT packet size must be 64");
// The MS OS 2.0 vendor code is in the BOS at 5 + 20 + 6 = 31 (see BenchDescriptors.h for the layout).
static_assert(RingStoreDownloadUsb::BosDescriptor[31] == DemoProducts::RingStoreDownloadMsOs20VendorCode, "the BOS must carry the ring store download vendor code");
static_assert(RingStoreDownloadUsb::VendorRequests.size() == 1, "one vendor request, the MS OS 2.0 descriptor");
static_assert(RingStoreDownloadUsb::VendorRequests[0].request == DemoProducts::RingStoreDownloadMsOs20VendorCode, "the vendor request must be the ring store download vendor code");
static_assert(RingStoreDownloadUsb::VendorRequests[0].index == usbMsOs20DescriptorIndex, "the MS OS 2.0 descriptor is requested with wIndex 7");
static_assert(UsbDeviceClassMatchesConfiguration(RingStoreDownloadUsb::Device, RingStoreDownloadUsb::Configuration), "device class must match the configuration");
static_assert(UsbDeviceSupportsBos(RingStoreDownloadUsb::Device), "a BOS needs bcdUSB 2.01 or later");
