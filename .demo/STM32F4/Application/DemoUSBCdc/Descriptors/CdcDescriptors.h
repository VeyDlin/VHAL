#pragma once
#include <Drivers/Interface/USB/Class/CDC/USBCdcAcmBuilder.h>
#include <Drivers/Interface/USB/Descriptor/Builder/USBConfigurationBuilder.h>
#include <Drivers/Interface/USB/Descriptor/Builder/USBDescriptors.h>
#include <Drivers/Interface/USB/Descriptor/USBDescriptorComposition.h>


namespace DemoUSBCdc {
	// The product ID of this demo: a pid.codes test value, for this demo only. Each demo has its own, because Windows caches the
	// descriptors of a vendor and product pair.
	constexpr uint16 VendorId = 0x1209;
	constexpr uint16 ProductId = 0x0008;
	constexpr uint16 DeviceRelease = 0x0100;
}


// The device: one CDC-ACM function, which the host sees as a COM port. The builder numbers the endpoints in order, so the
// notification endpoint is 0x81, the bulk IN endpoint 0x82 and the bulk OUT endpoint 0x03. The limit of three numbers keeps the
// device inside the four endpoints of the F4's OTG FS block.
//
// The string indexes are: manufacturer 1, product 2, the serial number 3 (filled in at run time) and the function name 4.
using CdcUsb = USBDescriptors<[] {
	return USBDeviceBuilder()
		.VendorId(DemoUSBCdc::VendorId)
		.ProductId(DemoUSBCdc::ProductId)
		.DeviceRelease(DemoUSBCdc::DeviceRelease)
		.Manufacturer("VHAL")
		.Product("USB Console")
		.SerialNumberAtRuntime()
		.EndpointNumberLimit(3)
		.Configuration(USBConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(USBCdcAcmBuilder()
				.Name("Console")));
}>;


// Offsets in the configuration: the 9-byte header, then the interface association (8 bytes at 9), the communication interface
// (number at 19), the notification endpoint (address at 47), the data interface (number at 54), the bulk IN endpoint (address at 63,
// packet size at 65) and the bulk OUT endpoint (address at 70, packet size at 72). The configuration is 75 bytes.
static_assert(USBDescriptorRead16(CdcUsb::Device, 8) == DemoUSBCdc::VendorId, "idVendor must be DemoUSBCdc::VendorId");
static_assert(USBDescriptorRead16(CdcUsb::Device, 10) == DemoUSBCdc::ProductId, "idProduct must be DemoUSBCdc::ProductId");
static_assert(USBDescriptorRead16(CdcUsb::Device, 12) == DemoUSBCdc::DeviceRelease, "bcdDevice must be DemoUSBCdc::DeviceRelease");
static_assert(USBDescriptorRead16(CdcUsb::Configuration, 2) == 75, "the configuration is 75 bytes");
static_assert(CdcUsb::Configuration[19] == 0, "the communication interface is interface 0");
static_assert(CdcUsb::Configuration[47] == 0x81, "the notification endpoint is 0x81");
static_assert(CdcUsb::Configuration[54] == 1, "the data interface is interface 1");
static_assert(CdcUsb::Configuration[63] == 0x82, "the bulk IN endpoint is 0x82");
static_assert(USBDescriptorRead16(CdcUsb::Configuration, 65) == 64, "the bulk IN packet size is 64");
static_assert(CdcUsb::Configuration[70] == 0x03, "the bulk OUT endpoint is 0x03");
static_assert(USBDescriptorRead16(CdcUsb::Configuration, 72) == 64, "the bulk OUT packet size is 64");
static_assert(
	USBDeviceClassMatchesConfiguration(CdcUsb::Device, CdcUsb::Configuration),
	"device class must match the configuration"
);
