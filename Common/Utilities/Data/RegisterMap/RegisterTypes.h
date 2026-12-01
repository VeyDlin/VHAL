#pragma once
#include <Utilities/DataTypes.h>


// The byte order of a multi-byte value, in memory or on a wire. It is the one byte order of VHAL.
enum class ByteOrder : uint8 {
	little,
	big
};


// The access a register or a value allows.
enum class RegisterAccess : uint8 {
	Read,
	Write,
	ReadWrite
};
