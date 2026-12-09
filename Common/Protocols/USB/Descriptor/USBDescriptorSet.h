#pragma once
#include <System/System.h>
#include <cstddef>
#include <span>


// The descriptors the device core answers from, as the application gives them. The bytes come from the constexpr builders
// (Protocols/USB/Descriptor/) or from the application's own constant arrays. The core reads the spans and never
// copies or changes them, so the data must stay valid for the life of the device (static or constexpr storage).
// No value here has a default: identities (vendor and product IDs, strings, serial number) always come from the application.


// A vendor request answered with fixed bytes, such as the Microsoft OS 2.0 descriptor. The core matches an IN request to
// the device with type Vendor and this bRequest and wIndex, and also wValue when matchValue is set. It sends the bytes
// truncated to wLength. The core does not interpret the bytes.
struct USBVendorDescriptor {
	// bRequest: the application's vendor code.
	uint8 request;
	// wIndex the request must carry, for example 7 for the MS OS 2.0 descriptor.
	uint16 index;
	std::span<const uint8> bytes;
	// wValue the request must carry when matchValue is set, for example the URL index of WebUSB GET_URL. Without matchValue
	// every wValue matches, which is what the MS OS 2.0 descriptor needs.
	uint16 value = 0;
	bool matchValue = false;
};


// Run-time strings one device can reserve, over all its functions (see USBDevice::SetRuntimeString()). The builder refuses a chain
// that reserves more, and the device keeps one slot for each.
constexpr std::size_t USBMaxRuntimeStrings = 4;


struct USBHighSpeedDescriptors;


// The forms a device with a high-speed configuration answers (USB 2.0 sections 9.2.6.6, 9.6.2 and 9.6.4). A set that gives none of them
// points to no USBHighSpeedDescriptors, so a full-speed device carries no high-speed data and links none of its checks. The check
// is a function pointer for the same reason: only a set that points to it links the code that validates the forms.
struct USBHighSpeedDescriptors {
	// High-speed configuration, with the same bytes as the full-speed configuration except the endpoint descriptors. The core answers it
	// when the device enumerated at high speed.
	std::span<const uint8> configuration = {};
	// The high-speed configuration with bDescriptorType 7 (USB 2.0 section 9.6.4). The core answers it while the device runs at full speed.
	// Empty: the other-speed request stalls.
	std::span<const uint8> otherSpeedConfigurationAtFullSpeed = {};
	// The full-speed configuration with bDescriptorType 7. The core answers it while the device runs at high speed. Empty: the request stalls.
	std::span<const uint8> otherSpeedConfigurationAtHighSpeed = {};
	// Device qualifier, 10 bytes (USB 2.0 section 9.6.2). Empty: the request stalls.
	std::span<const uint8> deviceQualifier = {};
	// Validates the forms against the full-speed configuration of the set. The core calls it while the set is checked, and a set whose
	// check is nullptr or returns false is invalid.
	bool (*check)(const USBHighSpeedDescriptors& forms, std::span<const uint8> fullSpeedConfiguration) = nullptr;
	// Answers the requests the forms own: the configuration (index 0) at high speed, the device qualifier, and the other-speed configuration
	// (index 0). Returns an empty span for every other request, which the core then answers as it does for any device. Like check, it is
	// named by the set, so only a set with forms links it.
	std::span<const uint8> (*answer)(const USBHighSpeedDescriptors& forms, uint8 descriptorType, uint8 descriptorIndex, bool atHighSpeed) = nullptr;
};


struct USBDescriptorSet {
	// Device descriptor, 18 bytes. bMaxPacketSize0 (byte 7) must be 64.
	std::span<const uint8> device;
	// Full-speed configuration descriptor with its interface, endpoint and class descriptors. wTotalLength must equal the
	// size. This is the only configuration: GET_DESCRIPTOR(Configuration) with index 0 returns it.
	std::span<const uint8> configuration;
	// Indexed by string index. strings[0] is the language ID descriptor, strings[n] answers index n. Each entry is a
	// complete descriptor (bLength, bDescriptorType 3, UTF-16LE text). An index past the end stalls the request.
	std::span<const std::span<const uint8>> strings;
	// Optional BOS descriptor followed by its device capabilities. Empty: there is no BOS, and GET_DESCRIPTOR(BOS) stalls.
	std::span<const uint8> bos;
	// Vendor requests answered from fixed bytes. Empty: every vendor request to the device is stalled.
	std::span<const USBVendorDescriptor> vendorRequests;
	// True when iSerialNumber names a string the application supplies at run time through USBDevice::SetSerialNumber(); the strings table then holds only a placeholder at that index.
	bool serialNumberAtRuntime = false;
	// The string indexes the set reserves for run-time strings, in the order the class builders asked for them. Each names a
	// placeholder in the strings table; USBDevice::SetRuntimeString() supplies its descriptor before Start(). Empty when none is reserved.
	std::span<const uint8> runtimeStringIndexes = {};
	// The high-speed forms (USBHighSpeedDescriptors). nullptr: the device has no high-speed form, and a port at high speed answers as at full speed.
	const USBHighSpeedDescriptors* highSpeed = nullptr;
};
