#pragma once
#include <Adapter/Utilities/UsbTypes.h>
#include <Protocols/Usb/Class/Audio/UsbAudioBuilder.h>
#include <Utilities/Data/ByteConverter.h>
#include <array>
#include <cstddef>
#include <span>


// What an audio function reads back from its layout (UsbFunctionLayout::descriptors): the stream formats, the endpoints and the
// feature unit controls the builder wrote. The function takes its formats from the descriptors, not from a second copy of the
// application's chain, so the descriptors and the function cannot disagree.
struct UsbAudioStreamLayout {
	bool present = false;
	uint8 interfaceNumber = 0;
	uint8 address = 0;
	uint16 packetBytes = 0;
	uint8 channels = 0;
	uint8 rateCount = 0;
	std::array<uint32, usbAudioMaxRates> rates{};
	bool rateControl = false;
	uint8 featureUnit = 0;
	bool volumeControl = false;
	bool muteControl = false;
};


struct UsbAudioLayout {
	bool found = false;
	uint8 controlInterface = 0;
	UsbAudioStreamLayout microphone;
	UsbAudioStreamLayout speaker;
};


// Reads the layout from the descriptor slice of an audio function. The builder wrote the slice, so a well-formed one always parses. A
// malformed one parses as far as it goes: found stays false or a stream stays absent, and the function refuses to configure.
constexpr UsbAudioLayout ParseUsbAudioLayout(std::span<const uint8> bytes) {
	UsbAudioLayout layout;
	uint8 interfaceNumber = 0;
	uint8 alternate = 0;
	uint8 subClass = 0;
	uint8 microphoneMaster = 0;
	uint8 speakerMaster = 0;
	UsbAudioStreamLayout* stream = nullptr;
	std::size_t offset = 0;
	while (offset + 2 <= bytes.size()) {
		std::size_t length = bytes[offset];
		if (length < 2 || offset + length > bytes.size()) {
			break;
		}

		uint8 type = bytes[offset + 1];
		if (type == static_cast<uint8>(UsbDescriptorType::Interface)) {
			if (length != 9) {
				break;
			}

			interfaceNumber = bytes[offset + 2];
			alternate = bytes[offset + 3];
			subClass = bytes[offset + 6];
			stream = nullptr;
			if (subClass == usbAudioControlSubClass && !layout.found) {
				layout.found = true;
				layout.controlInterface = interfaceNumber;
			}
		} else if (type == usbAudioClassSpecificInterface && length >= 3) {
			uint8 subtype = bytes[offset + 2];
			if (subClass == usbAudioControlSubClass) {
				// The feature units of the control interface. Their master channel holds the controls.
				if (subtype == usbAudioFeatureUnitSubtype && length >= 7) {
					uint8 unit = bytes[offset + 3];
					if (unit == usbAudioMicrophoneFeature) {
						microphoneMaster = bytes[offset + 6];
					}

					if (unit == usbAudioSpeakerFeature) {
						speakerMaster = bytes[offset + 6];
					}
				}
			} else if (subClass == usbAudioStreamingSubClass && alternate == 1) {
				if (subtype == usbAudioGeneralSubtype && length >= 7) {
					// bTerminalLink is the fourth byte of AS_GENERAL: bLength, type, subtype, then the link, and bDelay after it.
					uint8 link = bytes[offset + 3];
					stream = nullptr;
					if (link == usbAudioMicrophoneOutput) {
						stream = &layout.microphone;
					} else if (link == usbAudioSpeakerInput) {
						stream = &layout.speaker;
					}

					if (stream != nullptr) {
						stream->present = true;
						stream->interfaceNumber = interfaceNumber;
					}
				} else if (subtype == usbAudioFormatTypeSubtype && stream != nullptr && length >= 8) {
					stream->channels = bytes[offset + 4];
					uint8 count = bytes[offset + 7];
					if (count >= 1 && count <= usbAudioMaxRates && length >= 8 + 3 * static_cast<std::size_t>(count)) {
						stream->rateCount = count;
						for (std::size_t index = 0; index < count; index++) {
							std::size_t rateOffset = offset + 8 + 3 * index;
							stream->rates[index] = static_cast<uint32>(ByteConverter::Get<3, ByteOrder::little>(bytes, rateOffset));
						}
					}
				}
			}
		} else if (type == static_cast<uint8>(UsbDescriptorType::Endpoint) && stream != nullptr && alternate == 1 && length >= 7) {
			stream->address = bytes[offset + 2];
			stream->packetBytes = static_cast<uint16>(ByteConverter::Get<uint16, ByteOrder::little>(bytes, offset + 4));
		} else if (type == usbAudioClassSpecificEndpoint && stream != nullptr && alternate == 1 && length >= 4) {
			stream->rateControl = (bytes[offset + 3] & 0x01) != 0;
		}

		offset += length;
	}

	layout.microphone.featureUnit = usbAudioMicrophoneFeature;
	layout.microphone.muteControl = (microphoneMaster & usbAudioMuteBit) != 0;
	layout.microphone.volumeControl = (microphoneMaster & usbAudioVolumeBit) != 0;
	layout.speaker.featureUnit = usbAudioSpeakerFeature;
	layout.speaker.muteControl = (speakerMaster & usbAudioMuteBit) != 0;
	layout.speaker.volumeControl = (speakerMaster & usbAudioVolumeBit) != 0;
	return layout;
}
