#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/AdvertisingDataBuilder.h>
#include <Utilities/Data/ByteConverter.h>
#include <array>
#include <cstddef>
#include <cstring>


// The iBeacon frame: the advertising data of a beacon that a phone reads as a region. It is flags, then manufacturer data with the
// company identifier 0x004C, the type 0x02, the length 0x15 of the rest, the 16-byte proximity UUID as written, the major and the
// minor (both big-endian), and the measured power at one metre, a signed byte in dBm.
//
// Build() clears the builder and writes the whole frame, 30 bytes. The frame is all or nothing: a UUID that is not 16 bytes is
// refused before the builder is changed.
class IBeacon {
public:
	static constexpr uint16 companyIdentifier = 0x004C;
	static constexpr uint8 frameType = 0x02;
	static constexpr uint8 frameLength = 0x15;
	static constexpr std::size_t payloadSize = 23;


	static ResultStatus Build(
		AdvertisingDataBuilder& builder,
		const BLEAdapter::Uuid& uuid,
		uint16 major,
		uint16 minor,
		int8 measuredPower
	) {
		if (uuid.size != BLEAdapter::Uuid::maxSize) {
			return ResultStatus::invalidParameter;
		}

		std::array<uint8, payloadSize> payload = {};
		payload[0] = frameType;
		payload[1] = frameLength;
		std::memcpy(payload.data() + 2, uuid.bytes, BLEAdapter::Uuid::maxSize);
		ByteConverter::Put<uint16, ByteOrder::big>(payload.data(), 18, major);
		ByteConverter::Put<uint16, ByteOrder::big>(payload.data(), 20, minor);
		payload[22] = static_cast<uint8>(measuredPower);

		builder.Clear();
		uint8 flags = static_cast<uint8>(AdvertisingDataBuilder::flagGeneralDiscoverable | AdvertisingDataBuilder::flagBrEdrNotSupported);
		ResultStatus status = builder.AddFlags(flags);
		if (status != ResultStatus::ok) {
			return status;
		}

		return builder.AddManufacturerData(companyIdentifier, payload);
	}
};
