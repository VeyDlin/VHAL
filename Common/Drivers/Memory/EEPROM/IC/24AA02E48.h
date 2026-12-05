#pragma once
#include "../I2cEeprom.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <span>


namespace EEPROM {
	// 2 Kbit serial EEPROM: 256 bytes in 8-byte pages with a one-byte word address. The A0 to A2 pins are not connected, so the
	// 7-bit device address is always 0x50. The write cycle takes up to 5 ms. The upper half of the array (0x80 to 0xFF) is
	// permanently write-protected, and the factory EUI-48 node address lies in its last six bytes, 0xFA to 0xFF. Source: Microchip
	// DS20002124J, sections 5, 6.3 and 9 with Figure 9-2.
	class Chip24AA02E48: public I2cEeprom {
	public:
		// The first byte of the array that the chip permanently protects.
		static constexpr uint32 writeProtectedFrom = 0x80;


		// The first byte of the six-byte factory EUI-48 node address.
		static constexpr uint32 eui48Address = 0xFA;


		static constexpr Geometry chipGeometry{
			.capacity = 256,
			.pageSize = 8,
			.addressBytes = 1,
			.writeCycleMs = 5,
			.writeProtectedStart = writeProtectedFrom
		};


		Chip24AA02E48(AI2C &i2cBus):
			I2cEeprom(i2cBus, 0x50, chipGeometry)
		{

		}


		// Reads the factory EUI-48 node address. Array address 0xFA holds the first octet and 0xFF the last, so the bytes come back
		// in the order the address is written. A bus error is returned, never a zero address.
		Result<MacAddress> ReadEui48() {
			MacAddress address{};
			ResultStatus status = Read(eui48Address, std::span<uint8>(address.bytes, MacAddress::size));
			return Result<MacAddress>::Capture(status, address);
		}
	};
};
