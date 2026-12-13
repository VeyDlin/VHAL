#pragma once
#include <array>
#include <Adapter/UsbDeviceAdapter.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorUtility.h>
#include <Protocols/Usb/UsbProtocol.h>
#include <Utilities/CompileTime/Require.h>


// Device descriptor, 18 bytes (USB 2.0 section 9.6.1). Every argument is required and none has a default: the identities
// (idVendor, idProduct, bcdDevice, the string indexes) belong to the application. bMaxPacketSize0 must be the control packet
// size of the controller, because the host sizes its first GET_DESCRIPTOR from this byte. This builder cannot see the
// configuration or the BOS, so the rules that join them (device class, bcdUsb) are in USBDescriptorComposition.h.
constexpr std::array<uint8, 18> MakeUsbDeviceDescriptor(
	uint16 bcdUsb,
	uint8 deviceClass,
	uint8 deviceSubClass,
	uint8 deviceProtocol,
	uint8 maxPacketSize0,
	uint16 idVendor,
	uint16 idProduct,
	uint16 bcdDevice,
	uint8 manufacturerIndex,
	uint8 productIndex,
	uint8 serialNumberIndex,
	uint8 numConfigurations)
{
	Require<"USB: bcdUSB is USB 2.0 or later">(bcdUsb >= 0x0200);
	Require<"USB: bMaxPacketSize0 must equal the adapter's control packet size">(maxPacketSize0 == UsbDeviceAdapter::ControlMaxPacketSize);
	Require<"USB: the device core answers one configuration">(numConfigurations == 1);

	std::array<uint8, 18> bytes{};
	bytes[0] = 18;
	bytes[1] = static_cast<uint8>(UsbDescriptorType::Device);
	UsbDescriptorPut16(bytes, 2, bcdUsb);
	bytes[4] = deviceClass;
	bytes[5] = deviceSubClass;
	bytes[6] = deviceProtocol;
	bytes[7] = maxPacketSize0;
	UsbDescriptorPut16(bytes, 8, idVendor);
	UsbDescriptorPut16(bytes, 10, idProduct);
	UsbDescriptorPut16(bytes, 12, bcdDevice);
	bytes[14] = manufacturerIndex;
	bytes[15] = productIndex;
	bytes[16] = serialNumberIndex;
	bytes[17] = numConfigurations;
	return bytes;
}


// Device qualifier, 10 bytes (USB 2.0 section 9.6.2, Table 9-9): the device descriptor as it reads at the other speed. It takes the
// class triple, bcdUsb and bMaxPacketSize0 of the device, always one configuration, and bReserved 0. The class triple and bcdUsb are
// the device descriptor's, so the caller passes the same values it gives MakeUsbDeviceDescriptor().
constexpr std::array<uint8, 10> MakeUsbDeviceQualifierDescriptor(
	uint16 bcdUsb,
	uint8 deviceClass,
	uint8 deviceSubClass,
	uint8 deviceProtocol)
{
	Require<"USB: bcdUSB is USB 2.0 or later">(bcdUsb >= 0x0200);

	std::array<uint8, 10> bytes{};
	bytes[0] = 10;
	bytes[1] = static_cast<uint8>(UsbDescriptorType::DeviceQualifier);
	UsbDescriptorPut16(bytes, 2, bcdUsb);
	bytes[4] = deviceClass;
	bytes[5] = deviceSubClass;
	bytes[6] = deviceProtocol;
	bytes[7] = static_cast<uint8>(UsbDeviceAdapter::ControlMaxPacketSize);
	bytes[8] = 1;
	bytes[9] = 0;
	return bytes;
}
