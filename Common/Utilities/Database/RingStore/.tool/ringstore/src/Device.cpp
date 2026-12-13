#include "Device.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "DeviceSelection.h"
#include "StoreImage.h"
#include "SensorRecord.h"
#include "UsbBackend.h"


namespace RingStoreTool {


namespace {


// The text for several devices: their count and their serial numbers, so the user can pick one.
std::string SeveralDevicesText(const std::vector<UsbDeviceInfo>& devices) {
	std::string text = std::to_string(devices.size()) + " Ring Store Download devices are attached; pick one with --serial TEXT. Serials:";
	for (const UsbDeviceInfo& device : devices) {
		text += " " + (device.serial.empty() ? std::string("(unreadable)") : device.serial);
	}

	return text;
}


}


std::unique_ptr<IUsbBackend> OpenStoreDevice(const std::string& serial, std::string& error) {
	std::unique_ptr<IUsbBackend> backend = CreateBackend(BackendKind::LibUsb, error);
	if (!backend) {
		return nullptr;
	}

	std::vector<UsbDeviceInfo> devices;
	if (!backend->Enumerate(devices, RingStoreDownloadIdentity, error)) {
		return nullptr;
	}

	std::string chosenSerial;
	switch (SelectSingleDevice(devices, serial, chosenSerial)) {
		case SingleSelection::Chosen:
			break;

		case SingleSelection::NoDevice:
			error = DeviceNotAttachedMessage(RingStoreDownloadIdentity, std::string());
			return nullptr;

		case SingleSelection::SerialNotFound:
			error = DeviceNotAttachedMessage(RingStoreDownloadIdentity, serial);
			return nullptr;

		case SingleSelection::SerialShared:
			error = "two Ring Store Download devices report the serial '" + serial + "'; unplug one of them";
			return nullptr;

		case SingleSelection::Several:
			error = SeveralDevicesText(devices);
			return nullptr;
	}

	if (!backend->Open(chosenSerial, RingStoreDownloadIdentity, error)) {
		return nullptr;
	}

	return backend;
}


bool ReadInfo(IUsbBackend& backend, DeviceInfo& info, std::string& error) {
	std::array<std::uint8_t, RingStoreDownloadProtocol::InfoSize> bytes {};
	std::size_t received = 0;
	if (!backend.ControlIn(
		static_cast<std::uint8_t>(RingStoreDownloadProtocol::Request::GetInfo),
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
		error = "the device stores records of " + std::to_string(info.recordBytes) + " bytes; ringstore reads the " +
			std::to_string(sizeof(SensorRecord)) + "-byte SensorRecord";
		return false;
	}

	const std::uint32_t slotBytes = info.recordBytes + static_cast<std::uint32_t>(RingStore::slotChecksumBytes);
	if (info.eraseUnitBytes <= RingStore::sectorHeaderBytes + slotBytes) {
		error = "the erase unit of " + std::to_string(info.eraseUnitBytes) + " bytes holds no record";
		return false;
	}

	if (info.regionBytes < 2U * info.eraseUnitBytes) {
		error = "the region of " + std::to_string(info.regionBytes) + " bytes is smaller than two erase units";
		return false;
	}

	return true;
}


const char* StateName(RingStoreDownloadProtocol::State state) {
	switch (state) {
		case RingStoreDownloadProtocol::State::Idle:
			return "Idle";

		case RingStoreDownloadProtocol::State::Filling:
			return "Filling";

		case RingStoreDownloadProtocol::State::Streaming:
			return "Streaming";

		case RingStoreDownloadProtocol::State::Error:
			return "Error";

		case RingStoreDownloadProtocol::State::Formatting:
			return "Formatting";

		case RingStoreDownloadProtocol::State::Preparing:
			return "Preparing";
	}

	return "unknown";
}


bool SendRequest(
	IUsbBackend& backend,
	RingStoreDownloadProtocol::Request request,
	std::span<const std::uint8_t> data,
	std::string& error)
{
	return backend.ControlOut(static_cast<std::uint8_t>(request), 0, data, error);
}


bool AbortDevice(IUsbBackend& backend, std::string& error) {
	if (!SendRequest(backend, RingStoreDownloadProtocol::Request::Abort, std::span<const std::uint8_t>(), error)) {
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
