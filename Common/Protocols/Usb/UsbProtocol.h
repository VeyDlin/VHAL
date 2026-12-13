#pragma once
#include <Adapter/Utilities/UsbTypes.h>
#include <System/System.h>
#include <Utilities/Data/ByteConverter.h>

// USB 2.0 chapter 9 values for the device core and the classes. Enumerator values are the wire values. bRequest stays a
// plain uint8 in the setup packet, because class and vendor request codes belong to the application.


enum class UsbDirection : uint8 {
	Out = 0,
	In = 1
};


enum class UsbRequestType : uint8 {
	Standard = 0,
	Class = 1,
	Vendor = 2,
	Reserved = 3
};


// bmRequestType bits 4..0. Values above Other are reserved and match no recipient, so the core stalls such requests.
enum class UsbRecipient : uint8 {
	Device = 0,
	Interface = 1,
	Endpoint = 2,
	Other = 3
};


enum class UsbStandardRequest : uint8 {
	GetStatus = 0,
	ClearFeature = 1,
	SetFeature = 3,
	SetAddress = 5,
	GetDescriptor = 6,
	SetDescriptor = 7,
	GetConfiguration = 8,
	SetConfiguration = 9,
	GetInterface = 10,
	SetInterface = 11,
	SynchFrame = 12
};


enum class UsbDescriptorType : uint8 {
	Device = 1,
	Configuration = 2,
	String = 3,
	Interface = 4,
	Endpoint = 5,
	DeviceQualifier = 6,
	OtherSpeedConfiguration = 7,
	InterfacePower = 8,
	Otg = 9,
	Debug = 10,
	InterfaceAssociation = 11,
	Bos = 15,
	DeviceCapability = 16
};


// wValue of SET_FEATURE and CLEAR_FEATURE with the recipient selecting which feature it names.
enum class UsbFeature : uint16 {
	EndpointHalt = 0,
	DeviceRemoteWakeup = 1,
	TestMode = 2
};


enum class UsbDeviceState : uint8 {
	Detached,
	Default,
	Address,
	Configured,
	Suspended
};


// The name of a device state for a status line, as the USB 2.0 chapter 9 names it. A value outside the enum gives "Unknown", so a
// state added later shows as Unknown until its name is written here.
constexpr const char* UsbDeviceStateName(UsbDeviceState state) {
	switch (state) {
		case UsbDeviceState::Detached: {
			return "Detached";
		}

		case UsbDeviceState::Default: {
			return "Default";
		}

		case UsbDeviceState::Address: {
			return "Address";
		}

		case UsbDeviceState::Configured: {
			return "Configured";
		}

		case UsbDeviceState::Suspended: {
			return "Suspended";
		}
	}

	return "Unknown";
}


// bDeviceClass and bInterfaceClass values used by the stack.
enum class UsbClassCode : uint8 {
	// Device class only: the classes are given per interface.
	PerInterface = 0x00,
	Cdc = 0x02,
	Hid = 0x03,
	MassStorage = 0x08,
	// Device class 0xEF, subclass 0x02, protocol 0x01 marks a device that uses interface association descriptors.
	Miscellaneous = 0xEF,
	// Includes DFU (subclass 0x01).
	ApplicationSpecific = 0xFE,
	Vendor = 0xFF
};


// The SETUP packet decoded into fields. Parse() reads the little-endian wire fields, so the struct holds plain integers.
struct UsbSetupPacket {
	UsbDirection direction = UsbDirection::Out;
	UsbRequestType type = UsbRequestType::Standard;
	UsbRecipient recipient = UsbRecipient::Device;
	// bRequest. A UsbStandardRequest value when type is Standard.
	uint8 request = 0;
	uint16 value = 0;
	uint16 index = 0;
	// wLength: the number of bytes of the data stage the host expects. Zero means no data stage.
	uint16 length = 0;


	static constexpr UsbSetupPacket Parse(const UsbSetupBytes& bytes) noexcept {
		UsbSetupPacket packet;
		uint8 requestType = bytes.bytes[0];
		packet.direction = (requestType & 0x80) != 0 ? UsbDirection::In : UsbDirection::Out;
		packet.type = static_cast<UsbRequestType>((requestType >> 5) & 0x03);
		packet.recipient = static_cast<UsbRecipient>(requestType & 0x1F);
		packet.request = bytes.bytes[1];
		packet.value = ByteConverter::Get<uint16, ByteOrder::little>(bytes.bytes, 2);
		packet.index = ByteConverter::Get<uint16, ByteOrder::little>(bytes.bytes, 4);
		packet.length = ByteConverter::Get<uint16, ByteOrder::little>(bytes.bytes, 6);
		return packet;
	}


	// The inverse of Parse(). The host tests build their packets with it.
	constexpr UsbSetupBytes ToBytes() const noexcept {
		UsbSetupBytes bytes;
		uint8 directionBit = direction == UsbDirection::In ? 0x80 : 0x00;
		bytes.bytes[0] = static_cast<uint8>(directionBit | (static_cast<uint8>(type) << 5) | static_cast<uint8>(recipient));
		bytes.bytes[1] = request;
		ByteConverter::Put<uint16, ByteOrder::little>(bytes.bytes, 2, value);
		ByteConverter::Put<uint16, ByteOrder::little>(bytes.bytes, 4, index);
		ByteConverter::Put<uint16, ByteOrder::little>(bytes.bytes, 6, length);
		return bytes;
	}


	constexpr bool HasDataStage() const noexcept {
		return length != 0;
	}


	// GET_DESCRIPTOR: wValue high byte is the descriptor type, low byte the descriptor index.
	constexpr uint8 GetDescriptorType() const noexcept {
		return ByteConverter::GetHigh(value);
	}


	constexpr uint8 GetDescriptorIndex() const noexcept {
		return ByteConverter::GetLow(value);
	}


	// Interface and endpoint recipients: the low byte of wIndex is the interface number or the endpoint address.
	constexpr uint8 GetIndexLow() const noexcept {
		return ByteConverter::GetLow(index);
	}
};
