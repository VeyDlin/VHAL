#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <windows.h>
#include <winusb.h>

#include "UsbBackend.h"

// Native WinUSB backend. SetupAPI finds the device by the identity's interface GUID, WinUSB moves the data with
// overlapped requests, and several requests are in flight per direction.
class WinUsbBackend : public IUsbBackend {
private:
	HANDLE deviceHandle = INVALID_HANDLE_VALUE;
	WINUSB_INTERFACE_HANDLE interfaceHandle = nullptr;
	UsbDeviceIdentity openedIdentity {};


public:
	WinUsbBackend() = default;

	WinUsbBackend(const WinUsbBackend&) = delete;

	WinUsbBackend& operator=(const WinUsbBackend&) = delete;

	~WinUsbBackend() override;


	bool Enumerate(std::vector<UsbDeviceInfo>& devices, const UsbDeviceIdentity& identity, std::string& error) override;


	bool Open(const std::string& serial, const UsbDeviceIdentity& identity, std::string& error) override;


	void Close() override;


	bool Describe(std::string& text, std::string& error) override;


	bool ControlIn(
		std::uint8_t request,
		std::uint16_t value,
		std::span<std::uint8_t> data,
		std::size_t& received,
		std::string& error) override;


	bool ControlOut(
		std::uint8_t request,
		std::uint16_t value,
		std::span<const std::uint8_t> data,
		std::string& error) override;


	bool DrainBulkIn(std::string& error) override;


	bool RunBulk(BulkLane* inLane, BulkLane* outLane, std::string& error) override;
};
