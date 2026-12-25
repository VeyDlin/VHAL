#pragma once
#include <Board.h>
#include <DemoProducts.h>
#include <Protocols/Usb/Class/Cdc/UsbCdcNcmBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbConfigurationBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDescriptors.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorComposition.h>


// The descriptors of the network device: one CDC-NCM function, a communication interface with the notification endpoint 0x83 and the
// data interface with the bulk IN 0x81 and bulk OUT 0x02. The in-box drivers of Windows 10 2004 and later, Linux (cdc_ncm) and macOS
// bind to the class codes, so there is no INF and no WinUSB. The same function on every board; the product ID is the board's, so each board
// keeps its own descriptors in Windows.
//
// The order of the calls sets the string indexes: manufacturer 1, product 2, the serial number 3 (filled in at run time from the MCU's
// unique ID), the communication interface's name 4, and the run-time MAC string 5 (iMACAddress, given by SetRuntimeString()).
// A board with HighSpeed also gets the high-speed forms of the descriptors, which the boards without it do not have.
inline constexpr UsbDeviceBuilder BuildNetworkUsb() {
	UsbDeviceBuilder device = UsbDeviceBuilder()
		.VendorId(DemoProducts::VendorId)
		.ProductId(Board::ProductId)
		.DeviceRelease(DemoProducts::DeviceRelease)
		.Manufacturer("VHAL")
		.Product("NCM TCP/IP Demo")
		.SerialNumberAtRuntime()
		.Configuration(UsbConfigurationBuilder()
			.MaxPowerMilliamps(100)
			.Function(UsbCdcNcmBuilder()
				.Name("Ethernet over USB")
				.NotificationIn(0x83)
				.BulkIn(0x81)
				.BulkOut(0x02)));
	if constexpr (Board::HighSpeed) {
		device.HighSpeed();
	}

	return device;
}


using NetworkUsb = UsbDescriptors<&BuildNetworkUsb>;


// The same layout as the NCM function of the other network demo, which the offsets below rely on: the configuration is 94 bytes.
static_assert(UsbDescriptorRead16(NetworkUsb::Device, 8) == DemoProducts::VendorId, "idVendor must be DemoProducts::VendorId");
static_assert(UsbDescriptorRead16(NetworkUsb::Device, 10) == Board::ProductId, "idProduct must be the board's ProductId");
static_assert(UsbDescriptorRead16(NetworkUsb::Device, 12) == DemoProducts::DeviceRelease, "bcdDevice must be DemoProducts::DeviceRelease");
static_assert(UsbDescriptorRead16(NetworkUsb::Configuration, 2) == 94, "the configuration is 94 bytes");
static_assert(NetworkUsb::Configuration[4] == 2, "the configuration has two interfaces");
static_assert(NetworkUsb::Configuration[57] == 0x83, "the notification endpoint is 0x83");
static_assert(NetworkUsb::Configuration[82] == 0x81, "the bulk IN endpoint is 0x81");
static_assert(NetworkUsb::Configuration[89] == 0x02, "the bulk OUT endpoint is 0x02");
