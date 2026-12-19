#pragma once
#include <Utilities/DataTypes.h>
#include <cstddef>

namespace Vub {


// The commands of the VUB I2C wire, which every transaction starts with (the first byte of a write). Status and frame are read back:
// the status is 3 bytes, the frame is the pending packet. Packet and drop are written, with the packet after the packet command. The
// wire table, the let-go rule and the reads past the data are in the I2C slave link's header (I2cSlaveLink.h) and the spec, section 1
// of .design/vub-i2c-link.md.
enum class I2cLinkCommand : uint8 {
	Status = 0x01,
	Frame = 0x02,
	Packet = 0x03,
	Drop = 0x04
};


// The status is 3 bytes: the length of the pending packet as 2 bytes, little-endian, then the flags.
inline constexpr std::size_t i2cLinkStatusBytes = 3U;


// Bit 0 of the status flags: the slave's stack has room for a packet now. The other bits are 0 and the master ignores them.
inline constexpr uint8 i2cLinkReceiveFree = 0x01;


// What a read returns past the data, a frame read with nothing pending, and a read after an unknown command.
inline constexpr uint8 i2cLinkFillByte = 0xFF;

}
