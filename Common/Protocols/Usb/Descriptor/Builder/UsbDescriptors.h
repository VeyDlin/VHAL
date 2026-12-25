#pragma once
#include <array>
#include <cstddef>
#include <span>
#include <Protocols/Usb/Descriptor/Builder/UsbBuilderBuffer.h>
#include <Protocols/Usb/Descriptor/Builder/UsbConfigurationBuilder.h>
#include <Protocols/Usb/Descriptor/Builder/UsbDeviceBuilder.h>
#include <Protocols/Usb/Descriptor/MsOs20/UsbMsOs20DescriptorSet.h>
#include <Protocols/Usb/Descriptor/UsbConfigurationDescriptor.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorComposition.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorSet.h>
#include <Protocols/Usb/Descriptor/UsbHighSpeedDescriptorCheck.h>
#include <Protocols/Usb/Descriptor/WebUsb/UsbWebUsbPlatformCapability.h>
#include <Utilities/CompileTime/BuilderFunction.h>
#include <Protocols/Usb/Device/UsbFunction.h>


// The static storage of one device, built from a fluent chain. Usage:
//
//   using AppUsb = UsbDescriptors<+[] {
//       return UsbDeviceBuilder()
//           .VendorId(0x1209)
//           ...
//           .Configuration(UsbConfigurationBuilder()
//               .MaxPowerMilliamps(100)
//               .Function(UsbVendorBuilder().BulkIn(0x81).BulkOut(0x02)));
//   }>;
//
// The chain is a captureless lambda. The leading + converts it to the function pointer the template takes, so the parameter has
// an explicit type and no auto is needed. The chain runs at compile time. Each part is copied into an array of its exact size,
// a static constexpr member, so the spans of Set and Function() point into static storage and the device core can keep them for
// its lifetime. A rule violation in the chain is a compile error with its message.


// Copies the first Size bytes of a configuration body after its header check, sets bNumEndpoints of each interface and
// checks the composition (UsbFinalizeConfiguration). The header's bNumInterfaces must equal the count it returns.
template<std::size_t Size>
constexpr std::array<uint8, Size> UsbFinalizeExactConfiguration(const UsbBuildBuffer& buffer) {
	std::array<uint8, Size> bytes = UsbBuildExact<Size>(buffer);
	uint8 count = UsbFinalizeConfiguration(bytes);
	Require<"USB: bNumInterfaces must match the interfaces the configuration holds">(count == bytes[4]);
	return bytes;
}


// Splits the string bytes into one span per string descriptor, using the offsets the device builder recorded.
template<std::size_t Count>
constexpr std::array<std::span<const uint8>, Count> UsbSliceStrings(
	std::span<const uint8> bytes,
	const std::array<std::size_t, usbMaxStrings + 2>& offsets)
{
	std::array<std::span<const uint8>, Count> table{};
	for (std::size_t index = 0; index < Count; index++) {
		table[index] = bytes.subspan(offsets[index], offsets[index + 1] - offsets[index]);
	}

	return table;
}


// The number of vendor request entries: one for the MS OS 2.0 set and one for WebUSB GET_URL, when the device has them.
constexpr std::size_t UsbVendorRequestCount(const UsbDescriptorParts& parts) {
	return (parts.msOs20 ? 1 : 0) + (parts.webUsb ? 1 : 0);
}


// The vendor request table, MS OS 2.0 first and GET_URL second. When both use one vendor code, the core tells the entries
// apart by wIndex (7 for the set, 2 for GET_URL).
template<std::size_t Count>
constexpr std::array<UsbVendorDescriptor, Count> UsbVendorTable(
	const UsbDescriptorParts& parts,
	std::span<const uint8> msOs20Set,
	std::span<const uint8> webUsbUrl)
{
	std::array<UsbVendorDescriptor, Count> table{};
	std::size_t index = 0;
	if (parts.msOs20) {
		table[index] = MakeMsOs20VendorDescriptor(parts.msOs20VendorCode, msOs20Set);
		index++;
	}

	if (parts.webUsb) {
		table[index] = MakeWebUsbVendorDescriptor(parts.webUsbVendorCode, usbWebUsbLandingPageIndex, webUsbUrl);
	}

	return table;
}


// The endpoint address table of all functions, from the flat array the device builder keeps.
template<std::size_t Count>
constexpr std::array<uint8, Count> UsbCopyEndpointAddresses(const std::array<uint8, usbMaxEndpoints>& addresses) {
	std::array<uint8, Count> copy{};
	for (std::size_t index = 0; index < Count; index++) {
		copy[index] = addresses[index];
	}

	return copy;
}


// The first Count run-time string indexes, copied into an array of their exact size.
template<std::size_t Count>
constexpr std::array<uint8, Count> UsbCopyRuntimeStringIndexes(const std::array<uint8, usbMaxRuntimeStrings>& indexes) {
	std::array<uint8, Count> copy{};
	for (std::size_t index = 0; index < Count; index++) {
		copy[index] = indexes[index];
	}

	return copy;
}


// The bytes when Enabled, and an array of zero size otherwise. The device qualifier is built only for a device with HighSpeed().
template<bool Enabled, std::size_t Size>
constexpr std::array<uint8, Enabled ? Size : 0> UsbCopyIf(const std::array<uint8, Size>& source) {
	if constexpr (Enabled) {
		return source;
	} else {
		return {};
	}
}


// Interface numbers 0 to Count-1, in order. The configuration numbers its interfaces this way.
template<std::size_t Count>
constexpr std::array<uint8, Count> UsbSequentialInterfaces() {
	std::array<uint8, Count> numbers{};
	for (std::size_t index = 0; index < Count; index++) {
		numbers[index] = static_cast<uint8>(index);
	}

	return numbers;
}


// The parts of the chain Make builds. A namespace-scope variable template, so UsbDescriptors can declare its public members
// first: a static member initializer needs its operands declared before it, and these parts are computed once per Make.
template<auto Make>
requires BuilderFunctionOf<Make, UsbDeviceBuilder>
inline constexpr UsbDescriptorParts usbBuiltParts = Make().Build();


template<auto Make>
requires BuilderFunctionOf<Make, UsbDeviceBuilder>
class UsbDescriptors {
public:
	static constexpr std::array<uint8, 18> Device = usbBuiltParts<Make>.device;
	static constexpr std::array<uint8, usbBuiltParts<Make>.configuration.size> Configuration =
		UsbFinalizeExactConfiguration<usbBuiltParts<Make>.configuration.size>(usbBuiltParts<Make>.configuration);
	static constexpr std::array<uint8, usbBuiltParts<Make>.strings.size> StringBytes =
		UsbBuildExact<usbBuiltParts<Make>.strings.size>(usbBuiltParts<Make>.strings);
	static constexpr std::array<std::span<const uint8>, usbBuiltParts<Make>.stringCount> StringTable =
		UsbSliceStrings<usbBuiltParts<Make>.stringCount>(StringBytes, usbBuiltParts<Make>.stringOffsets);
	static constexpr std::array<uint8, usbBuiltParts<Make>.bos.size> BosDescriptor = UsbBuildExact<usbBuiltParts<Make>.bos.size>(usbBuiltParts<Make>.bos);
	static constexpr std::array<uint8, usbBuiltParts<Make>.msOs20Set.size> MsOs20Set =
		UsbBuildExact<usbBuiltParts<Make>.msOs20Set.size>(usbBuiltParts<Make>.msOs20Set);
	static constexpr std::array<uint8, usbBuiltParts<Make>.webUsbUrl.size> WebUsbUrl =
		UsbBuildExact<usbBuiltParts<Make>.webUsbUrl.size>(usbBuiltParts<Make>.webUsbUrl);
	static constexpr std::array<UsbVendorDescriptor, UsbVendorRequestCount(usbBuiltParts<Make>)> VendorRequests =
		UsbVendorTable<UsbVendorRequestCount(usbBuiltParts<Make>)>(usbBuiltParts<Make>, MsOs20Set, WebUsbUrl);
	static constexpr std::array<uint8, usbBuiltParts<Make>.interfaceCount> InterfaceNumbers =
		UsbSequentialInterfaces<usbBuiltParts<Make>.interfaceCount>();
	static constexpr std::array<uint8, usbBuiltParts<Make>.endpointAddressCount> EndpointAddresses =
		UsbCopyEndpointAddresses<usbBuiltParts<Make>.endpointAddressCount>(usbBuiltParts<Make>.endpointAddresses);
	static constexpr std::array<uint8, usbBuiltParts<Make>.runtimeStringIndexCount> RuntimeStringIndexes =
		UsbCopyRuntimeStringIndexes<usbBuiltParts<Make>.runtimeStringIndexCount>(usbBuiltParts<Make>.runtimeStringIndexes);
	// The high-speed forms exist only when the chain calls HighSpeed(); otherwise each is an array of zero size.
	static constexpr std::array<uint8, usbBuiltParts<Make>.highSpeed ? usbBuiltParts<Make>.configuration.size : 0> HighSpeedConfiguration =
		UsbHighSpeedIf<usbBuiltParts<Make>.highSpeed>(Configuration);
	static constexpr std::array<uint8, usbBuiltParts<Make>.highSpeed ? usbBuiltParts<Make>.configuration.size : 0> OtherSpeedConfigurationAtFullSpeed =
		UsbOtherSpeedIf<usbBuiltParts<Make>.highSpeed>(HighSpeedConfiguration);
	static constexpr std::array<uint8, usbBuiltParts<Make>.highSpeed ? usbBuiltParts<Make>.configuration.size : 0> OtherSpeedConfigurationAtHighSpeed =
		UsbOtherSpeedIf<usbBuiltParts<Make>.highSpeed>(Configuration);
	static constexpr std::array<uint8, usbBuiltParts<Make>.highSpeed ? usbDeviceQualifierBytes : 0> DeviceQualifier =
		UsbCopyIf<usbBuiltParts<Make>.highSpeed>(usbBuiltParts<Make>.deviceQualifier);
	// The check is named only for a chain with the forms, so a full-speed chain does not link it.
	static constexpr UsbHighSpeedDescriptors HighSpeed = {
		HighSpeedConfiguration,
		OtherSpeedConfigurationAtFullSpeed,
		OtherSpeedConfigurationAtHighSpeed,
		DeviceQualifier,
		usbBuiltParts<Make>.highSpeed ? &UsbCheckHighSpeedForms : nullptr,
		usbBuiltParts<Make>.highSpeed ? &UsbAnswerHighSpeedDescriptor : nullptr
	};
	static constexpr const UsbHighSpeedDescriptors* HighSpeedForms = usbBuiltParts<Make>.highSpeed ? &HighSpeed : nullptr;
	static constexpr UsbDescriptorSet Set = {
		Device,
		Configuration,
		StringTable,
		BosDescriptor,
		VendorRequests,
		usbBuiltParts<Make>.serialNumberAtRuntime,
		RuntimeStringIndexes,
		HighSpeedForms
	};


	static_assert(UsbDeviceClassMatchesConfiguration(Device, Configuration), "the device class does not match the configuration's interface associations");
	static_assert(UsbDeviceBosMatches(Device, BosDescriptor), "a device with a BOS announces bcdUSB 0x0201 or later");
	// The static members above are built on first use, so the high-speed rules (an isochronous endpoint is refused) are checked here, in the
	// class, for any chain that calls HighSpeed(): the forms are built only then.
	static_assert(usbBuiltParts<Make>.highSpeed ? HighSpeed.configuration.size() != 0 : HighSpeed.configuration.size() == 0, "USB: the high-speed configuration is built");


	// The function's layout: its interface numbers, its endpoint addresses in the order its class requested them, and its slice
	// of the configuration descriptor (its interface association first, when it has one). consteval: the call is evaluated at
	// compile time, so a call with an index that is not a constant is a compile error and cannot reach the link.
	static consteval UsbFunctionLayout Function(std::size_t index) {
		Require<"USB: function index is outside the configuration">(index < usbBuiltParts<Make>.functionCount);
		const UsbFunctionRecord& record = usbBuiltParts<Make>.functions[index];
		return UsbFunctionLayout{
			std::span<const uint8>(InterfaceNumbers).subspan(record.firstInterface, record.interfaceCount),
			std::span<const uint8>(EndpointAddresses).subspan(record.endpointStart, record.endpointCount),
			std::span<const uint8>(Configuration).subspan(record.descriptorOffset, record.descriptorSize),
			std::span<const uint8>(RuntimeStringIndexes).subspan(record.runtimeStart, record.runtimeCount)
		};
	}
};
