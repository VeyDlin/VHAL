#pragma once
#include <Adapter/BLEAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <cstddef>
#include <span>
#include <string_view>


// Writes the advertising data of the legacy advertising PDU: a sequence of structures, each a length byte, a type byte and a value.
// The builder writes into the caller's buffer of 31 bytes, so it allocates nothing. Data() returns the bytes written so far, for
// AdvertisingConfig::advertisingData or AdvertisingConfig::scanResponseData.
//
// A structure that does not fit returns outOfRange, and it is checked before the first byte is written. The bytes that are already
// in the buffer, and the length of the data, stay as they were. A call that fails never leaves a half structure.
//
// Values are little-endian on the air, as the specification sends them: a 16-bit UUID, a company identifier, an appearance. A 128-bit
// UUID is written reversed from its written order, because the air sends the least significant byte first.
class AdvertisingDataBuilder {
public:
	// The flags field (0x01): the discoverable modes and whether the device supports BR/EDR.
	static constexpr uint8 flagLimitedDiscoverable = 0x01;
	static constexpr uint8 flagGeneralDiscoverable = 0x02;
	static constexpr uint8 flagBrEdrNotSupported = 0x04;

	// The types of the structures this builder writes. The name and manufacturer types are BLEAdapter's.
	static constexpr uint8 typeFlags = 0x01;
	static constexpr uint8 typeUuids16 = 0x03;
	static constexpr uint8 typeUuids128 = 0x07;
	static constexpr uint8 typeTxPowerLevel = 0x0A;
	static constexpr uint8 typeServiceData16 = 0x16;
	static constexpr uint8 typeAppearance = 0x19;


private:
	std::span<uint8, BLEAdapter::maxLegacyDataSize> buffer;
	std::size_t used = 0;


public:
	// The storage is the caller's, and must outlive the builder and the advertising that uses Data().
	explicit AdvertisingDataBuilder(std::span<uint8, BLEAdapter::maxLegacyDataSize> storage)
		: buffer(storage) {
	}


	// Empties the data. The buffer's bytes are not cleared, only the length.
	void Clear() {
		used = 0;
	}


	std::span<const uint8> Data() const {
		return std::span<const uint8>(buffer.data(), used);
	}


	std::size_t GetSize() const {
		return used;
	}


	// The bytes that a structure can still use. A structure of n bytes of value takes n + 2.
	std::size_t GetFreeSize() const {
		return buffer.size() - used;
	}


	ResultStatus AddFlags(uint8 flags) {
		std::size_t payload = 0;
		ResultStatus status = OpenStructure(typeFlags, 1, payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		buffer[payload] = flags;
		return ResultStatus::ok;
	}


	// The complete local name. A name that does not fit is refused; a shorter name is the way to fit it.
	ResultStatus AddCompleteName(std::string_view name) {
		return AddText(BLEAdapter::fieldCompleteName, name);
	}


	ResultStatus AddShortName(std::string_view name) {
		return AddText(BLEAdapter::fieldShortName, name);
	}


	// The complete list of 16-bit service UUIDs. An empty list writes nothing and is ok.
	ResultStatus AddUuids16(std::span<const uint16> uuids) {
		if (uuids.empty()) {
			return ResultStatus::ok;
		}

		std::size_t payload = 0;
		ResultStatus status = OpenStructure(typeUuids16, uuids.size() * 2, payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < uuids.size(); index++) {
			ByteConverter::Put<uint16, ByteOrder::little>(buffer.data(), payload + index * 2, uuids[index]);
		}

		return ResultStatus::ok;
	}


	// The complete list of 128-bit service UUIDs. Every UUID must be 16 bytes long, or the whole call is invalidParameter.
	ResultStatus AddUuids128(std::span<const BLEAdapter::Uuid> uuids) {
		for (const BLEAdapter::Uuid& uuid : uuids) {
			if (uuid.size != BLEAdapter::Uuid::maxSize) {
				return ResultStatus::invalidParameter;
			}
		}

		if (uuids.empty()) {
			return ResultStatus::ok;
		}

		std::size_t payload = 0;
		ResultStatus status = OpenStructure(typeUuids128, uuids.size() * BLEAdapter::Uuid::maxSize, payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < uuids.size(); index++) {
			for (uint8 byte = 0; byte < BLEAdapter::Uuid::maxSize; byte++) {
				buffer[payload + index * BLEAdapter::Uuid::maxSize + byte] = uuids[index].bytes[BLEAdapter::Uuid::maxSize - 1 - byte];
			}
		}

		return ResultStatus::ok;
	}


	// Service data for a 16-bit service UUID: the UUID, then the data the service defines.
	ResultStatus AddServiceData16(uint16 serviceUuid, std::span<const uint8> data) {
		std::size_t payload = 0;
		ResultStatus status = OpenStructure(typeServiceData16, data.size() + 2, payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		ByteConverter::Put<uint16, ByteOrder::little>(buffer.data(), payload, serviceUuid);
		CopyBytes(payload + 2, data);
		return ResultStatus::ok;
	}


	// Manufacturer data: the company identifier from the Bluetooth SIG, then the data the company defines.
	ResultStatus AddManufacturerData(uint16 companyIdentifier, std::span<const uint8> data) {
		std::size_t payload = 0;
		ResultStatus status = OpenStructure(BLEAdapter::fieldManufacturerData, data.size() + 2, payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		ByteConverter::Put<uint16, ByteOrder::little>(buffer.data(), payload, companyIdentifier);
		CopyBytes(payload + 2, data);
		return ResultStatus::ok;
	}


	// The transmit power in dBm, a signed byte.
	ResultStatus AddTxPower(int8 dBm) {
		std::size_t payload = 0;
		ResultStatus status = OpenStructure(typeTxPowerLevel, 1, payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		buffer[payload] = static_cast<uint8>(dBm);
		return ResultStatus::ok;
	}


	ResultStatus AddAppearance(uint16 appearance) {
		std::size_t payload = 0;
		ResultStatus status = OpenStructure(typeAppearance, 2, payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		ByteConverter::Put<uint16, ByteOrder::little>(buffer.data(), payload, appearance);
		return ResultStatus::ok;
	}


private:
	// Checks that a structure of payloadSize bytes fits. On success it writes the length and the type, and returns the offset of the
	// payload, which the caller fills in before it returns. The length byte counts the type and the payload.
	ResultStatus OpenStructure(uint8 type, std::size_t payloadSize, std::size_t& payloadOffset) {
		if (payloadSize + 2 > GetFreeSize()) {
			return ResultStatus::outOfRange;
		}

		buffer[used] = static_cast<uint8>(payloadSize + 1);
		buffer[used + 1] = type;
		payloadOffset = used + 2;
		used += payloadSize + 2;
		return ResultStatus::ok;
	}


	ResultStatus AddText(uint8 type, std::string_view text) {
		std::size_t payload = 0;
		ResultStatus status = OpenStructure(type, text.size(), payload);
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < text.size(); index++) {
			buffer[payload + index] = static_cast<uint8>(text[index]);
		}

		return ResultStatus::ok;
	}


	void CopyBytes(std::size_t offset, std::span<const uint8> data) {
		for (std::size_t index = 0; index < data.size(); index++) {
			buffer[offset + index] = data[index];
		}
	}
};
