#include <Utilities/Checksum/CRC/Crc.h>
#include <Utilities/Checksum/CRC/CrcParameters.h>
#include <Utilities/Checksum/CRC/Engine/CrcBitwise.h>
#include <Utilities/Checksum/CRC/Engine/CrcSlicing.h>
#include <Utilities/Checksum/CRC/Preset/Crc4Itu.h>
#include <Utilities/Checksum/CRC/Preset/Crc5Usb.h>
#include <Utilities/Checksum/CRC/Preset/Crc8Maxim.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Arc.h>
#include <Utilities/Checksum/CRC/Preset/Crc32C.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <vector>

namespace {


// The slicing engine against the bitwise engine, which is the reference of the library. Each reflected parameter set of 1 to 32 bits is
// checked over the lengths 0 to 70 and some long ones, each at the start offsets 0 to 7 of a buffer, so the span starts at every alignment
// the buffer has. Each message is also added in parts of uneven sizes, with empty parts and a tail that is shorter than a step. A normal
// input is not supported, so the test does not take the presets that have one.


using Checksum::Crc;
using Checksum::CrcBitwise;
using Checksum::CrcParameters;
using Checksum::CrcSlicing;


int failures = 0;


// The message of a length: a deterministic byte pattern, so a failure repeats.
std::vector<uint8> MakeBuffer(std::size_t size) {
	std::vector<uint8> buffer(size);
	uint32 state = 0x9E3779B9u;
	for (std::size_t index = 0; index < size; index++) {
		state = state * 1664525u + 1013904223u;
		buffer[index] = static_cast<uint8>(state >> 24);
	}

	return buffer;
}


// The lengths checked: 0 to 70, every one, and some longer ones around the word and the table sizes.
const std::array<std::size_t, 10> LongLengths = {255, 256, 257, 1000, 1031, 1032, 1033, 2048, 4099, 4096};


template<typename Slicing, typename Bitwise>
void CheckOffsetsAndLengths(const char* name, const std::vector<uint8>& buffer, std::size_t length, std::size_t offset) {
	const std::span<const uint8> message(buffer.data() + offset, length);
	const uint64 expected = static_cast<uint64>(Bitwise::Calculate(message));
	const uint64 actual = static_cast<uint64>(Slicing::Calculate(message));
	if (actual != expected) {
		failures++;
		std::printf("SLICING %s: %zu bytes at offset %zu gives 0x%llX, the bitwise engine gives 0x%llX\n", name, length, offset,
			static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected));
	}
}


// The message in parts of the sizes cycled from the table, the last part cut at the end. Each part is added to one object.
template<typename Slicing, typename Bitwise>
void CheckUnevenParts(const char* name, const std::vector<uint8>& buffer, std::size_t length, std::size_t offset) {
	static constexpr std::array<std::size_t, 8> partSizes = {1, 7, 0, 3, 8, 13, 2, 5};
	const std::span<const uint8> message(buffer.data() + offset, length);
	const uint64 expected = static_cast<uint64>(Bitwise::Calculate(message));
	Slicing crc;
	std::size_t position = 0;
	std::size_t step = 0;
	while (position < length) {
		const std::size_t size = std::min<std::size_t>(partSizes[step % partSizes.size()], length - position);
		crc.Add(message.subspan(position, size));
		position += size;
		step++;
	}

	crc.Add(message.subspan(length));
	if (static_cast<uint64>(crc.Get()) != expected) {
		failures++;
		std::printf("SLICING %s: %zu bytes at offset %zu in uneven parts gives 0x%llX, expected 0x%llX\n", name, length, offset,
			static_cast<unsigned long long>(crc.Get()), static_cast<unsigned long long>(expected));
	}
}


template<CrcParameters Parameters>
void CheckParameters(const char* name) {
	using Slicing = Crc<Parameters, CrcSlicing>;
	using Bitwise = Crc<Parameters, CrcBitwise>;
	static_assert(Slicing::checked);
	static_assert(CrcSlicing::Supports<Parameters>());

	const std::vector<uint8> buffer = MakeBuffer(4200);
	for (std::size_t offset = 0; offset < 8; offset++) {
		for (std::size_t length = 0; length <= 70; length++) {
			CheckOffsetsAndLengths<Slicing, Bitwise>(name, buffer, length, offset);
			CheckUnevenParts<Slicing, Bitwise>(name, buffer, length, offset);
		}

		for (std::size_t length : LongLengths) {
			CheckOffsetsAndLengths<Slicing, Bitwise>(name, buffer, length, offset);
			CheckUnevenParts<Slicing, Bitwise>(name, buffer, length, offset);
		}
	}
}
}


int main() {
	CheckParameters<Checksum::Crc4Itu::parameters>("Crc4Itu");
	CheckParameters<Checksum::Crc5Usb::parameters>("Crc5Usb");
	CheckParameters<Checksum::Crc8Maxim::parameters>("Crc8Maxim");
	CheckParameters<Checksum::Crc16Arc::parameters>("Crc16Arc");
	CheckParameters<Checksum::Crc32C::parameters>("Crc32C");
	CheckParameters<Checksum::Crc32IsoHdlc::parameters>("Crc32IsoHdlc");

	// Widths below 8 have no table of their own: the 32-bit register keeps the bits above the width at zero, so the same tables serve.
	CheckParameters<CrcParameters().Width(1).Polynomial(0x1).Initial(0x1).ReflectIn().ReflectOut()>("width 1");
	CheckParameters<CrcParameters().Width(3).Polynomial(0x5).Initial(0x6).FinalXor(0x1).ReflectIn().ReflectOut()>("width 3");
	CheckParameters<CrcParameters().Width(17).Polynomial(0x1A0F3).Initial(0x1F0B5).FinalXor(0x0ED31).ReflectIn().ReflectOut()>("width 17");
	CheckParameters<CrcParameters().Width(31).Polynomial(0x02608EDB).Initial(0x7EADBEEF).FinalXor(0x3C2B1A09).ReflectIn().ReflectOut()>("width 31");

	if (failures != 0) {
		std::printf("%d slicing check(s) failed\n", failures);
		return 1;
	}

	std::printf("all slicing checks passed\n");
	return 0;
}
