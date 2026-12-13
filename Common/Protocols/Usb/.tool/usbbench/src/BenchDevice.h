#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "BenchProtocol.h"
#include "DeviceSelection.h"
#include "UsbBackend.h"

// The name usbbench gives its device in messages: "<count> benchmark device(s) could not be read", "benchmark 0000:0000 ... not attached".
inline constexpr const char* BenchDeviceName = "benchmark";


// The identity of the benchmark device, from BenchProtocol.
inline UsbDeviceIdentity BenchIdentity() {
	UsbDeviceIdentity identity {};
	identity.vendorId = BenchProtocol::VendorId;
	identity.productId = BenchProtocol::ProductId;
	identity.interfaceGuid = BenchProtocol::InterfaceGuid;
	identity.interfaceNumber = BenchProtocol::InterfaceNumber;
	identity.bulkInAddress = BenchProtocol::BulkInAddress;
	identity.bulkOutAddress = BenchProtocol::BulkOutAddress;
	identity.deviceName = BenchDeviceName;
	return identity;
}


// Vendor request of the benchmark protocol, device to host.
inline bool BenchControlIn(
	IUsbBackend& backend,
	BenchProtocol::Request request,
	std::uint16_t value,
	std::span<std::uint8_t> data,
	std::size_t& received,
	std::string& error)
{
	return backend.ControlIn(static_cast<std::uint8_t>(request), value, data, received, error);
}


// Vendor request of the benchmark protocol, host to device, without a data stage.
inline bool BenchControlOut(
	IUsbBackend& backend,
	BenchProtocol::Request request,
	std::uint16_t value,
	std::string& error)
{
	return backend.ControlOut(static_cast<std::uint8_t>(request), value, {}, error);
}


// The text the user sees when the benchmark device is not attached.
inline std::string NoDeviceMessage() {
	return DeviceNotAttachedMessage(BenchIdentity(), std::string());
}


// The same, for a device that was asked for by its serial number.
inline std::string NoDeviceMessage(const std::string& serial) {
	return DeviceNotAttachedMessage(BenchIdentity(), serial);
}
