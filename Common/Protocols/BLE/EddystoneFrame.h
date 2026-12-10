#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/AdvertisingDataBuilder.h>
#include <Utilities/Data/ByteConverter.h>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <string_view>


// The Eddystone frames of the Google beacon format, on the service 0xFEAA: the unique identifier (UID), the URL, and the telemetry
// (TLM). Each frame is advertised as service data, after the flags and the service UUID list, so a scanner that knows the service
// reads it. The multi-byte fields are big-endian, as the Eddystone specification defines them.
//
// Every Build() clears the builder and writes the whole frame. A URL that cannot be encoded is refused before the builder is changed.
class EddystoneFrame {
public:
	static constexpr uint16 serviceUuid = 0xFEAA;

	static constexpr uint8 frameTypeUniqueIdentifier = 0x00;
	static constexpr uint8 frameTypeUniformResourceLocator = 0x10;
	static constexpr uint8 frameTypeTelemetry = 0x20;
	static constexpr uint8 telemetryVersion = 0x00;

	static constexpr std::size_t namespaceSize = 10;
	static constexpr std::size_t instanceSize = 6;

	// The longest encoded URL, after the scheme byte. With the flags and the service fields it makes the whole advertisement 31 bytes.
	static constexpr std::size_t maxEncodedUrlSize = 17;

	// The temperature that a beacon without a sensor reports. It is 8.8 fixed point, so 0x8000 is not a number the sensor can give.
	static constexpr int16 temperatureNotSupported = static_cast<int16>(0x8000U);


private:
	struct Expansion {
		std::string_view text;
		uint8 code;
	};


	// The schemes, longest first where one is a prefix of another. The second byte of the frame is the code of the scheme.
	static constexpr std::array<Expansion, 4> schemes = {{
		{ "http://www.", 0x00 },
		{ "https://www.", 0x01 },
		{ "http://", 0x02 },
		{ "https://", 0x03 },
	}};


	// The endings, the ones with a slash first, so that ".com/" is not read as ".com" followed by a slash.
	static constexpr std::array<Expansion, 14> expansions = {{
		{ ".com/", 0x00 },
		{ ".org/", 0x01 },
		{ ".edu/", 0x02 },
		{ ".net/", 0x03 },
		{ ".info/", 0x04 },
		{ ".biz/", 0x05 },
		{ ".gov/", 0x06 },
		{ ".com", 0x07 },
		{ ".org", 0x08 },
		{ ".edu", 0x09 },
		{ ".net", 0x0A },
		{ ".info", 0x0B },
		{ ".biz", 0x0C },
		{ ".gov", 0x0D },
	}};


public:
	// The namespace and the instance are the beacon's identity. The frame is 20 bytes.
	static ResultStatus BuildUniqueIdentifier(
		AdvertisingDataBuilder& builder,
		const std::array<uint8, namespaceSize>& namespaceIdentifier,
		const std::array<uint8, instanceSize>& instanceIdentifier,
		int8 txPowerAtZeroMetres
	) {
		std::array<uint8, 20> frame = {};
		frame[0] = frameTypeUniqueIdentifier;
		frame[1] = static_cast<uint8>(txPowerAtZeroMetres);
		std::memcpy(frame.data() + 2, namespaceIdentifier.data(), namespaceSize);
		std::memcpy(frame.data() + 12, instanceIdentifier.data(), instanceSize);
		// Bytes 18 and 19 are reserved and stay zero.

		return AddServiceFrame(builder, frame);
	}


	// The URL is a scheme and the rest of the address. The scheme is one of http://www., https://www., http:// and https://, and the
	// common endings (.com/, .org/ and so on) are replaced by one-byte codes. A URL with no known scheme, or one that is too long after
	// the encoding, is refused with invalidParameter.
	static ResultStatus BuildUniformResourceLocator(AdvertisingDataBuilder& builder, std::string_view url, int8 txPowerAtZeroMetres) {
		std::array<uint8, 20> frame = {};
		std::size_t frameSize = 0;
		ResultStatus status = EncodeUniformResourceLocator(url, frame, frameSize);
		if (status != ResultStatus::ok) {
			return status;
		}

		frame[0] = frameTypeUniformResourceLocator;
		frame[1] = static_cast<uint8>(txPowerAtZeroMetres);
		return AddServiceFrame(builder, std::span<const uint8>(frame.data(), frameSize));
	}


	// The telemetry of the beacon. Its battery voltage is in millivolts, its temperature is 8.8 fixed point (temperatureNotSupported
	// when there is no sensor), its advertising count is the number of frames sent, and its time is the time since power-on in tenths of
	// a second. The frame is 14 bytes.
	static ResultStatus BuildTelemetry(
		AdvertisingDataBuilder& builder,
		uint16 batteryMillivolts,
		int16 temperature,
		uint32 advertisingFrameCount,
		uint32 tenthsOfSecondsSincePowerOn
	) {
		std::array<uint8, 14> frame = {};
		frame[0] = frameTypeTelemetry;
		frame[1] = telemetryVersion;
		ByteConverter::Put<uint16, ByteOrder::big>(frame.data(), 2, batteryMillivolts);
		ByteConverter::Put<uint16, ByteOrder::big>(frame.data(), 4, static_cast<uint16>(temperature));
		ByteConverter::Put<uint32, ByteOrder::big>(frame.data(), 6, advertisingFrameCount);
		ByteConverter::Put<uint32, ByteOrder::big>(frame.data(), 10, tenthsOfSecondsSincePowerOn);

		return AddServiceFrame(builder, frame);
	}


private:
	// Writes the frame's flags, the service UUID list and the service data of the frame, after a clear of the builder.
	static ResultStatus AddServiceFrame(AdvertisingDataBuilder& builder, std::span<const uint8> frame) {
		builder.Clear();

		uint8 flags = static_cast<uint8>(AdvertisingDataBuilder::flagGeneralDiscoverable | AdvertisingDataBuilder::flagBrEdrNotSupported);
		ResultStatus status = builder.AddFlags(flags);
		if (status != ResultStatus::ok) {
			return status;
		}

		const std::array<uint16, 1> uuids = { serviceUuid };
		status = builder.AddUuids16(uuids);
		if (status != ResultStatus::ok) {
			return status;
		}

		return builder.AddServiceData16(serviceUuid, frame);
	}


	// The frame is the type, the power and the encoded URL. The encoded part holds at most maxEncodedUrlSize bytes.
	static ResultStatus EncodeUniformResourceLocator(std::string_view url, std::array<uint8, 20>& frame, std::size_t& frameSize) {
		const Expansion* scheme = nullptr;
		for (const Expansion& candidate : schemes) {
			if (url.starts_with(candidate.text)) {
				scheme = &candidate;
				break;
			}
		}

		if (scheme == nullptr) {
			return ResultStatus::invalidParameter;
		}

		frame[2] = scheme->code;
		frameSize = 3;
		url.remove_prefix(scheme->text.size());

		while (!url.empty()) {
			const Expansion* ending = nullptr;
			for (const Expansion& candidate : expansions) {
				if (url.starts_with(candidate.text)) {
					ending = &candidate;
					break;
				}
			}

			if (frameSize - 3 == maxEncodedUrlSize) {
				return ResultStatus::invalidParameter;
			}

			if (ending != nullptr) {
				frame[frameSize] = ending->code;
				frameSize++;
				url.remove_prefix(ending->text.size());
			} else {
				frame[frameSize] = static_cast<uint8>(url.front());
				frameSize++;
				url.remove_prefix(1);
			}
		}

		return ResultStatus::ok;
	}
};
