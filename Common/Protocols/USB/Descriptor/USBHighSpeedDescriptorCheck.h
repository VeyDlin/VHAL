#pragma once
#include <System/System.h>
#include <cstddef>
#include <span>
#include <Protocols/USB/USBProtocol.h>
#include <Protocols/USB/Descriptor/USBDescriptorSet.h>


// The check of a set's high-speed forms, which the core calls through USBHighSpeedDescriptors::check. It lives in its own header
// so that only a set that gives high-speed forms links it: a full-speed set points to nothing and never names this function.


// The configuration header is 9 bytes, and bConfigurationValue is byte 5 of it (USB 2.0 section 9.6.3).
constexpr std::size_t USBConfigurationHeaderBytes = 9;
constexpr std::size_t USBConfigurationValueOffset = 5;
// The device qualifier is 10 bytes: bLength 10, bDescriptorType 6 (USB 2.0 section 9.6.2).
constexpr std::size_t USBDeviceQualifierBytes = 10;


// Reads a little-endian 16-bit field. The caller checks that both bytes exist.
inline uint16 USBReadLittleEndian16(std::span<const uint8> bytes, std::size_t offset) {
	return static_cast<uint16>(bytes[offset] | (bytes[offset + 1] << 8));
}


// The highest endpoint number the configuration names, over every interface and alternate setting. The walk stops at a length below 2 or
// past the end, so it never reads outside the configuration.
inline uint8 USBHighestEndpointNumber(std::span<const uint8> configuration) {
	uint8 highest = 0;
	std::size_t offset = USBConfigurationHeaderBytes;
	while (offset + 2 <= configuration.size()) {
		std::size_t length = configuration[offset];
		if (length < 2 || offset + length > configuration.size()) {
			break;
		}

		if (configuration[offset + 1] == static_cast<uint8>(USBDescriptorType::Endpoint) && length >= 3) {
			uint8 number = static_cast<uint8>(configuration[offset + 2] & 0x0F);
			if (number > highest) {
				highest = number;
			}
		}

		offset += length;
	}

	return highest;
}


// A configuration of the given type (Configuration or OtherSpeedConfiguration): its header is present, its type is right, wTotalLength
// equals its size, and bConfigurationValue is not 0 (0 means not configured).
inline bool USBIsConfigurationShaped(std::span<const uint8> configuration, USBDescriptorType type) {
	if (configuration.size() < USBConfigurationHeaderBytes || configuration[1] != static_cast<uint8>(type)) {
		return false;
	}

	return USBReadLittleEndian16(configuration, 2) == configuration.size() && configuration[USBConfigurationValueOffset] != 0;
}


// An other-speed configuration is optional, so an empty one is valid. Otherwise it is shaped as type 7 and names the highest endpoint number
// of the full-speed configuration, because the port takes that number once (SetHighestEndpointNumber()).
inline bool USBIsOtherSpeedConfigurationValid(std::span<const uint8> configuration, uint8 highest) {
	if (configuration.empty()) {
		return true;
	}

	return USBIsConfigurationShaped(configuration, USBDescriptorType::OtherSpeedConfiguration)
		&& USBHighestEndpointNumber(configuration) == highest;
}


// The forms of a set with high-speed forms: the answer function, a high-speed configuration of its own (type 2, same highest endpoint
// number), the two other-speed forms when given, and a device qualifier of 10 bytes when given. The qualifier is optional, and so is each
// other-speed form. The core calls the answer without a check of its own, so a missing one fails here.
inline bool USBCheckHighSpeedForms(const USBHighSpeedDescriptors& forms, std::span<const uint8> fullSpeedConfiguration) {
	if (forms.answer == nullptr) {
		return false;
	}

	uint8 highest = USBHighestEndpointNumber(fullSpeedConfiguration);
	if (!USBIsConfigurationShaped(forms.configuration, USBDescriptorType::Configuration)
		|| USBHighestEndpointNumber(forms.configuration) != highest) {
		return false;
	}

	if (!USBIsOtherSpeedConfigurationValid(forms.otherSpeedConfigurationAtFullSpeed, highest)
		|| !USBIsOtherSpeedConfigurationValid(forms.otherSpeedConfigurationAtHighSpeed, highest)) {
		return false;
	}

	if (forms.deviceQualifier.empty()) {
		return true;
	}

	return forms.deviceQualifier.size() == USBDeviceQualifierBytes && forms.deviceQualifier[0] == USBDeviceQualifierBytes
		&& forms.deviceQualifier[1] == static_cast<uint8>(USBDescriptorType::DeviceQualifier);
}


// The bytes that answer a request the high-speed forms own, or an empty span for any other request. The configuration at index 0 is
// answered only at high speed: at full speed the core answers the full-speed configuration itself.
inline std::span<const uint8> USBAnswerHighSpeedDescriptor(const USBHighSpeedDescriptors& forms, uint8 descriptorType, uint8 descriptorIndex, bool atHighSpeed) {
	if (descriptorType == static_cast<uint8>(USBDescriptorType::Configuration) && descriptorIndex == 0 && atHighSpeed) {
		return forms.configuration;
	}

	if (descriptorType == static_cast<uint8>(USBDescriptorType::DeviceQualifier)) {
		return forms.deviceQualifier;
	}

	// The other-speed configuration is the one of the speed the device is not running at.
	if (descriptorType == static_cast<uint8>(USBDescriptorType::OtherSpeedConfiguration) && descriptorIndex == 0) {
		return atHighSpeed ? forms.otherSpeedConfigurationAtHighSpeed : forms.otherSpeedConfigurationAtFullSpeed;
	}

	return {};
}
