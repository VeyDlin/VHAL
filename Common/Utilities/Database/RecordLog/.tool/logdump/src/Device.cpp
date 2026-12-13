#include "Device.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "DeviceSelection.h"
#include "LogImage.h"
#include "SensorRecord.h"
#include "UsbBackend.h"


namespace LogDump {


namespace {


// Reads a little-endian uint64 at offset of bytes.
std::uint64_t ReadLittleEndian64(std::span<const std::uint8_t> bytes, std::size_t offset) {
	std::uint64_t low = ReadLittleEndian32(bytes, offset);
	std::uint64_t high = ReadLittleEndian32(bytes, offset + 4U);
	return low | (high << 32U);
}


// The text for several devices: their count and their serial numbers, so the user can pick one.
std::string SeveralDevicesText(const std::vector<UsbDeviceInfo>& devices) {
	std::string text = std::to_string(devices.size()) + " Log Download devices are attached; pick one with --serial TEXT. Serials:";
	for (const UsbDeviceInfo& device : devices) {
		text += " " + (device.serial.empty() ? std::string("(unreadable)") : device.serial);
	}

	return text;
}


bool DecodeInfo(std::span<const std::uint8_t> bytes, DeviceInfo& info, std::string& error) {
	if (bytes.size() < LogDownloadProtocol::InfoSize) {
		error = "GetInfo answered " + std::to_string(bytes.size()) + " bytes, expected " + std::to_string(LogDownloadProtocol::InfoSize);
		return false;
	}

	using Layout = LogDownloadProtocol::InfoLayout;
	info.version = ReadLittleEndian32(bytes, Layout::version);
	if (info.version != LogDownloadProtocol::Version) {
		error = "device protocol version " + std::to_string(info.version) + ", this tool needs " +
			std::to_string(LogDownloadProtocol::Version);
		return false;
	}

	info.regionStart = ReadLittleEndian32(bytes, Layout::regionStart);
	info.regionBytes = ReadLittleEndian32(bytes, Layout::regionBytes);
	info.eraseUnitBytes = ReadLittleEndian32(bytes, Layout::eraseUnitBytes);
	info.recordBytes = ReadLittleEndian32(bytes, Layout::recordBytes);
	info.slotBytes = ReadLittleEndian32(bytes, Layout::slotBytes);
	info.state = static_cast<LogDownloadProtocol::State>(ReadLittleEndian32(bytes, Layout::state));
	info.recordsWritten = ReadLittleEndian32(bytes, Layout::recordsWritten);
	info.recordsRequested = ReadLittleEndian32(bytes, Layout::recordsRequested);
	info.errorStatus = ReadLittleEndian32(bytes, Layout::errorStatus);
	info.streamBytesSent = ReadLittleEndian64(bytes, Layout::streamBytesSent);
	info.eraseUnitsDone = ReadLittleEndian32(bytes, Layout::eraseUnitsDone);
	info.eraseUnitsTotal = ReadLittleEndian32(bytes, Layout::eraseUnitsTotal);
	return true;
}


}


std::unique_ptr<IUsbBackend> OpenLogDevice(const std::string& serial, std::string& error) {
	std::unique_ptr<IUsbBackend> backend = CreateBackend(BackendKind::LibUsb, error);
	if (!backend) {
		return nullptr;
	}

	std::vector<UsbDeviceInfo> devices;
	if (!backend->Enumerate(devices, LogDownloadIdentity, error)) {
		return nullptr;
	}

	std::string chosenSerial;
	switch (SelectSingleDevice(devices, serial, chosenSerial)) {
		case SingleSelection::Chosen:
			break;

		case SingleSelection::NoDevice:
			error = DeviceNotAttachedMessage(LogDownloadIdentity, std::string());
			return nullptr;

		case SingleSelection::SerialNotFound:
			error = DeviceNotAttachedMessage(LogDownloadIdentity, serial);
			return nullptr;

		case SingleSelection::SerialShared:
			error = "two Log Download devices report the serial '" + serial + "'; unplug one of them";
			return nullptr;

		case SingleSelection::Several:
			error = SeveralDevicesText(devices);
			return nullptr;
	}

	if (!backend->Open(chosenSerial, LogDownloadIdentity, error)) {
		return nullptr;
	}

	return backend;
}


bool ReadInfo(IUsbBackend& backend, DeviceInfo& info, std::string& error) {
	std::array<std::uint8_t, LogDownloadProtocol::InfoSize> bytes {};
	std::size_t received = 0;
	if (!backend.ControlIn(
		static_cast<std::uint8_t>(LogDownloadProtocol::Request::GetInfo),
		0,
		std::span<std::uint8_t>(bytes),
		received,
		error))
	{
		return false;
	}

	return DecodeInfo(std::span<const std::uint8_t>(bytes.data(), received), info, error);
}


bool CheckLayout(const DeviceInfo& info, std::string& error) {
	if (info.recordBytes != static_cast<std::uint32_t>(sizeof(SensorRecord))) {
		error = "the device logs records of " + std::to_string(info.recordBytes) + " bytes; logdump reads the " +
			std::to_string(sizeof(SensorRecord)) + "-byte SensorRecord";
		return false;
	}

	const std::uint32_t slotBytes = info.recordBytes + static_cast<std::uint32_t>(RecordLog::slotChecksumBytes);
	if (info.eraseUnitBytes <= RecordLog::sectorHeaderBytes + slotBytes) {
		error = "the erase unit of " + std::to_string(info.eraseUnitBytes) + " bytes holds no record";
		return false;
	}

	if (info.regionBytes < 2U * info.eraseUnitBytes) {
		error = "the region of " + std::to_string(info.regionBytes) + " bytes is smaller than two erase units";
		return false;
	}

	return true;
}


const char* StateName(LogDownloadProtocol::State state) {
	switch (state) {
		case LogDownloadProtocol::State::Idle:
			return "Idle";

		case LogDownloadProtocol::State::Filling:
			return "Filling";

		case LogDownloadProtocol::State::Streaming:
			return "Streaming";

		case LogDownloadProtocol::State::Error:
			return "Error";

		case LogDownloadProtocol::State::Formatting:
			return "Formatting";
	}

	return "unknown";
}


bool SendRequest(
	IUsbBackend& backend,
	LogDownloadProtocol::Request request,
	std::span<const std::uint8_t> data,
	std::string& error)
{
	return backend.ControlOut(static_cast<std::uint8_t>(request), 0, data, error);
}


bool AbortDevice(IUsbBackend& backend, std::string& error) {
	if (!SendRequest(backend, LogDownloadProtocol::Request::Abort, std::span<const std::uint8_t>(), error)) {
		return false;
	}

	return backend.DrainBulkIn(error);
}


void WriteLittleEndian32(std::uint32_t value, std::span<std::uint8_t> bytes, std::size_t offset) {
	for (std::size_t index = 0; index < 4; index++) {
		bytes[offset + index] = static_cast<std::uint8_t>((value >> (8U * index)) & 0xFFU);
	}
}


}
