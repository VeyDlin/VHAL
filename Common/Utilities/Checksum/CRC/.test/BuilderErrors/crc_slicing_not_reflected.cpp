// expect: CRC slicing: the engine takes reflected CRCs of 1 to 32 bits: refin and refout must both be set
#include <Utilities/Checksum/CRC/Engine/CrcSlicing.h>
#include <Utilities/DataTypes.h>
#include <span>


// A CRC-16 with no reflection: the slicing tables are built on the reflected register, so the engine's Run refuses the parameters.
inline constexpr Checksum::CrcParameters normal = Checksum::CrcParameters()
	.Width(16)
	.Polynomial(0x1021);


inline constexpr uint32 unused = Checksum::CrcSlicing::Run<normal>(0, std::span<const uint8>());
