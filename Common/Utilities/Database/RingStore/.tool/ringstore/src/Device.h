#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

#include "DemoProducts.h"
#include "DownloadProtocol.h"
#include "UsbBackend.h"


namespace RingStoreTool {


// The identity of the ring store download demo on the nRF52840: its VID and PID, the WinUSB interface GUID and the bulk endpoints.
inline constexpr UsbDeviceIdentity RingStoreDownloadIdentity = {
	.vendorId = DemoProducts::VendorId,
	.productId = DemoProducts::RingStoreDownloadProductId,
	.interfaceGuid = DemoProducts::RingStoreDownloadInterfaceGuid,
	.interfaceNumber = DemoProducts::RingStoreDownloadVendorBulkInterface,
	.bulkInAddress = DemoProducts::RingStoreDownloadBulkInAddress,
	.bulkOutAddress = DemoProducts::RingStoreDownloadBulkOutAddress,
	.deviceName = "ring store download"
};


// The GetInfo answer, decoded. The fields are the ones of RingStoreDownloadProtocol::InfoLayout.
struct DeviceInfo {
	std::uint32_t version = 0;
	std::uint32_t regionStart = 0;
	std::uint32_t regionBytes = 0;
	std::uint32_t eraseUnitBytes = 0;
	std::uint32_t recordBytes = 0;
	std::uint32_t slotBytes = 0;
	RingStoreDownloadProtocol::State state = RingStoreDownloadProtocol::State::Idle;
	std::uint32_t recordsWritten = 0;
	std::uint32_t recordsRequested = 0;
	std::uint32_t errorStatus = 0;
	std::uint64_t streamBytesSent = 0;
	std::uint32_t eraseUnitsDone = 0;
	std::uint32_t eraseUnitsTotal = 0;
};


// Opens the one device the command acts on: the one attached, or the one named by serial. Several devices without a serial, or no
// device with it, is an error, and error says which.
std::unique_ptr<IUsbBackend> OpenStoreDevice(const std::string& serial, std::string& error);

// Reads GetInfo and decodes it. A short answer or another layout version is an error.
bool ReadInfo(IUsbBackend& backend, DeviceInfo& info, std::string& error);

// Refuses a layout the decoder cannot read: records that are not SensorRecord, and erase units too small for a slot.
bool CheckLayout(const DeviceInfo& info, std::string& error);

// The name of a state as the user reads it: "Idle", "Filling", "Streaming", "Error", "Formatting".
const char* StateName(RingStoreDownloadProtocol::State state);

// Sends a request with no wValue: the code is the request, and the data stage is data (empty for none).
bool SendRequest(
	IUsbBackend& backend,
	RingStoreDownloadProtocol::Request request,
	std::span<const std::uint8_t> data,
	std::string& error);

// Sends Abort, then drains the bulk IN data the stopped stream may still have in the pipe. Used by every path that stops the device.
bool AbortDevice(IUsbBackend& backend, std::string& error);

// Writes a 32-bit value little-endian at offset of bytes.
void WriteLittleEndian32(std::uint32_t value, std::span<std::uint8_t> bytes, std::size_t offset);


}
