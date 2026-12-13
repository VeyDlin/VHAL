#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

class BulkLane;

enum class BackendKind : std::uint8_t {
	LibUsb,
	WinUsb
};

// One device found by IUsbBackend::Enumerate. `serial` is empty when the device could not be read, and then
// `problem` says why. `location` tells two boards with the same serial number apart on the bus.
struct UsbDeviceInfo {
	std::string serial;
	std::string location;
	std::string problem;
};

// What a tool needs to find its device and talk to it: the USB IDs, the interface and its two bulk endpoints. Each tool
// fills one in and passes it to every backend call. `deviceName` is the name the tool gives its device in messages.
struct UsbDeviceIdentity {
	std::uint16_t vendorId;
	std::uint16_t productId;
	const char* interfaceGuid;
	std::uint8_t interfaceNumber;
	std::uint8_t bulkInAddress;
	std::uint8_t bulkOutAddress;
	const char* deviceName;
};

// Every bulk transfer times out after this long: libusb sets it per transfer, WinUSB as the pipe policy. A device that
// stops answering fails the run instead of hanging it, and an aborted transfer also ends within this time.
inline constexpr std::uint32_t BulkTimeoutMs = 5000;
// Vendor requests time out after this long, on both backends.
inline constexpr std::uint32_t ControlTimeoutMs = 2000;
// The drain reads bulk IN until one read gets nothing for this long.
inline constexpr std::uint32_t DrainQuietMs = 50;
inline constexpr std::size_t DrainChunkBytes = 16384;
// More stale data than this during the drain means the device did not stop streaming when told to.
inline constexpr std::size_t MaxDrainBytes = 1024 * 1024;
// bmRequestType of the vendor requests to the device's interface.
inline constexpr std::uint8_t VendorRequestIn = 0xC1;
inline constexpr std::uint8_t VendorRequestOut = 0x41;

// Access to the device. Both backends issue the same vendor requests and move bulk data on the endpoints named by the
// identity; only the USB API underneath differs. The backend knows nothing about the protocol: the request codes and
// the identity come from the tool.
class IUsbBackend {
public:
	virtual ~IUsbBackend() = default;

	// Lists every attached device with the identity's vendor and product IDs, with its serial number. A device is opened
	// only long enough to read the string, so listing claims nothing and can run while another device is streaming.
	virtual bool Enumerate(std::vector<UsbDeviceInfo>& devices, const UsbDeviceIdentity& identity, std::string& error) = 0;

	// Finds the device by identity.vendorId/productId, opens it and claims identity.interfaceNumber. With a serial number
	// only the device that reports it is opened; an empty serial takes the first device found. The backend keeps the
	// identity for the later calls.
	virtual bool Open(const std::string& serial, const UsbDeviceIdentity& identity, std::string& error) = 0;

	virtual void Close() = 0;

	// Appends a summary of the device and its descriptors to `text`.
	virtual bool Describe(std::string& text, std::string& error) = 0;

	// Vendor request to the opened interface, device to host. `request` is the raw bRequest.
	virtual bool ControlIn(
		std::uint8_t request,
		std::uint16_t value,
		std::span<std::uint8_t> data,
		std::size_t& received,
		std::string& error) = 0;

	// Vendor request to the opened interface, host to device, with `data` as the data stage. An empty span sends no
	// data stage (wLength 0). `request` is the raw bRequest.
	virtual bool ControlOut(
		std::uint8_t request,
		std::uint16_t value,
		std::span<const std::uint8_t> data,
		std::string& error) = 0;

	// Reads bulk IN until it is quiet, discarding the data. Used before a run to clear stale stream data.
	virtual bool DrainBulkIn(std::string& error) = 0;

	// Runs the lanes that are not null with several transfers in flight each. Either lane may be null. Returns only
	// after every transfer it started has finished, on success and on failure, so the lanes and the backend's
	// buffers are never used by the USB stack after the call.
	virtual bool RunBulk(BulkLane* inLane, BulkLane* outLane, std::string& error) = 0;
};

// Creates the backend. The winusb backend exists on Windows only.
std::unique_ptr<IUsbBackend> CreateBackend(BackendKind kind, std::string& error);

const char* BackendName(BackendKind kind);
