#pragma once
#include <DemoProducts.h>
#include <LogDownloadProtocol.h>
#include <Protocols/USB/Class/Vendor/UsbVendorBuilder.h>
#include <Protocols/USB/Descriptor/Builder/UsbConfigurationBuilder.h>
#include <Protocols/USB/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/USB/Descriptor/MsOs20/UsbMsOs20DescriptorSet.h>
#include <Protocols/USB/Descriptor/UsbDescriptorComposition.h>


// The descriptors of the log download device: one vendor bulk function with WinUSB, so Windows binds the driver with no install. The
// identities come from DemoProducts.h. The order of the calls sets the string indexes: manufacturer 1, product 2, the serial number 3
// and the interface name 4. The serial number string is filled in at run time from the nRF52840's device ID (DemoLogDownload.cpp).
using LogDownloadUsb = UsbDescriptors<[] {
	return UsbDeviceBuilder()
		.VendorId(DemoProducts::VendorId)
		.ProductId(DemoProducts::LogDownloadProductId)
		.DeviceRelease(DemoProducts::DeviceRelease)
		.Manufacturer("VHAL")
		.Product("Log Download")
		.SerialNumberAtRuntime()
		.MsOs20VendorCode(DemoProducts::LogDownloadMsOs20VendorCode)
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbVendorBuilder()
				.Name("Vendor bulk")
				.BulkIn(DemoProducts::LogDownloadBulkInAddress)
				.BulkOut(DemoProducts::LogDownloadBulkOutAddress)
				.WinUsb(DemoProducts::LogDownloadInterfaceGuid)));
}>;


// logdump finds the device by these values, and the host's requests are answered from these bytes. The asserts read the bytes the
// core will serve, so a value written at the wrong offset fails the build instead of the PC tool.
// Offsets: device descriptor idVendor 8, idProduct 10, bcdDevice 12. Configuration: interface number 9 + 2, bulk IN address 18 + 2 and
// wMaxPacketSize 18 + 4, bulk OUT address 25 + 2 and wMaxPacketSize 25 + 4.
static_assert(UsbDescriptorRead16(LogDownloadUsb::Device, 8) == DemoProducts::VendorId, "idVendor must be DemoProducts::VendorId");
static_assert(UsbDescriptorRead16(LogDownloadUsb::Device, 10) == DemoProducts::LogDownloadProductId, "idProduct must be the log download PID");
static_assert(UsbDescriptorRead16(LogDownloadUsb::Device, 12) == DemoProducts::DeviceRelease, "bcdDevice must be DemoProducts::DeviceRelease");
static_assert(LogDownloadUsb::Configuration[11] == DemoProducts::LogDownloadVendorBulkInterface, "the vendor interface must be interface 0");
static_assert(LogDownloadUsb::Configuration[20] == DemoProducts::LogDownloadBulkInAddress, "the bulk IN endpoint must be 0x81");
static_assert(LogDownloadUsb::Configuration[27] == DemoProducts::LogDownloadBulkOutAddress, "the bulk OUT endpoint must be 0x02");
static_assert(UsbDescriptorRead16(LogDownloadUsb::Configuration, 22) == LogDownloadProtocol::BulkPacketSize, "bulk IN packet size must be 64");
static_assert(UsbDescriptorRead16(LogDownloadUsb::Configuration, 29) == LogDownloadProtocol::BulkPacketSize, "bulk OUT packet size must be 64");
// The MS OS 2.0 vendor code is in the BOS at 5 + 20 + 6 = 31 (see BenchDescriptors.h for the layout).
static_assert(LogDownloadUsb::BosDescriptor[31] == DemoProducts::LogDownloadMsOs20VendorCode, "the BOS must carry the log download vendor code");
static_assert(LogDownloadUsb::VendorRequests.size() == 1, "one vendor request, the MS OS 2.0 descriptor");
static_assert(LogDownloadUsb::VendorRequests[0].request == DemoProducts::LogDownloadMsOs20VendorCode, "the vendor request must be the log download vendor code");
static_assert(LogDownloadUsb::VendorRequests[0].index == usbMsOs20DescriptorIndex, "the MS OS 2.0 descriptor is requested with wIndex 7");
static_assert(UsbDeviceClassMatchesConfiguration(LogDownloadUsb::Device, LogDownloadUsb::Configuration), "device class must match the configuration");
static_assert(UsbDeviceSupportsBos(LogDownloadUsb::Device), "a BOS needs bcdUSB 2.01 or later");
