#pragma once
#include <Adapter/BLEAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <array>


// The assigned numbers of the Presentation Format descriptor, from the Bluetooth SIG assigned numbers. A descriptor takes them
// as template arguments, so the code names a format and a unit and holds no bare number.
class PresentationFormatCodes {
public:
	// Format: the type of the value.
	static constexpr uint8 formatBoolean = 0x01;
	static constexpr uint8 formatUint8 = 0x04;
	static constexpr uint8 formatUint16 = 0x06;
	static constexpr uint8 formatUint32 = 0x08;
	static constexpr uint8 formatSint8 = 0x0C;
	static constexpr uint8 formatSint16 = 0x0E;
	static constexpr uint8 formatSint32 = 0x10;
	static constexpr uint8 formatFloat32 = 0x14;
	static constexpr uint8 formatUtf8String = 0x19;

	// Unit: the physical unit of the value, a 16-bit assigned number.
	static constexpr uint16 unitUnitless = 0x2700;
	static constexpr uint16 unitMetre = 0x2701;
	static constexpr uint16 unitKilogram = 0x2702;
	static constexpr uint16 unitSecond = 0x2703;
	static constexpr uint16 unitAmpere = 0x2704;
	static constexpr uint16 unitKelvin = 0x2705;
	static constexpr uint16 unitDegreeCelsius = 0x272F;
	static constexpr uint16 unitPercentage = 0x27AD;

	// Namespace: 0x01 is the Bluetooth SIG assigned numbers, the only one in use.
	static constexpr uint8 namespaceBluetoothSig = 0x01;

	// Description: 0x0000 is unknown, the value when no description of the value applies.
	static constexpr uint16 descriptionUnknown = 0x0000;
};


// The Characteristic Presentation Format descriptor (0x2904). It is seven bytes: the format, the exponent (a signed power of ten the
// raw value is multiplied by), the unit, the namespace and the description, the last two little-endian. The bytes are a constant in
// flash, so the descriptor keeps no copy and needs no RAM for them. Its value cannot be written.
//
// The arguments are the template parameters, for example PresentationFormatDescriptor<PresentationFormatCodes::formatSint16, -2,
// PresentationFormatCodes::unitDegreeCelsius> describes a temperature in hundredths of a degree.
template<
	uint8 Format,
	int8 Exponent,
	uint16 Unit,
	uint8 Namespace = PresentationFormatCodes::namespaceBluetoothSig,
	uint16 Description = PresentationFormatCodes::descriptionUnknown>
class PresentationFormatDescriptor : public BLEAdapter::Descriptor {
public:
	static constexpr uint16 descriptorUuid = 0x2904;
	static constexpr uint16 encodedSize = 7;


private:
	// Built from the template arguments at compile time, and placed in flash.
	static constexpr std::array<uint8, encodedSize> encoded = {
		Format,
		static_cast<uint8>(Exponent),
		ByteConverter::GetLow(Unit),
		ByteConverter::GetHigh(Unit),
		Namespace,
		ByteConverter::GetLow(Description),
		ByteConverter::GetHigh(Description),
	};


public:
	PresentationFormatDescriptor()
		: BLEAdapter::Descriptor(BLEAdapter::Uuid(descriptorUuid), { .read = true }, encoded.data(), encodedSize) {
	}
};
