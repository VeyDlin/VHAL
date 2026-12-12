#include <Utilities/Checksum/CRC/Preset/Crc32C.h>
#include <Utilities/Database/EBDB/Storage/Format.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

#include "EBDBTestRunner.h"


// The CRC-32C the database uses is VHAL's Checksum::Crc32C. These checks hold the properties the store relies on: the check value,
// continuation of a message from the CRC of its head (the block checksum of the format is built from three such parts), and that the
// table engine the store uses agrees with the bitwise engine of the preset.


namespace {


std::span<const uint8> BytesOf(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8*>(text.data()), text.size());
}


}  // namespace


EBDB_TEST(Crc32cMatchesTheCheckValue) {
	EBDB_CHECK(Checksum::Crc32C::Calculate(BytesOf("123456789")) == 0xE3069283U);
}


EBDB_TEST(Crc32cOfNothingIsZero) {
	EBDB_CHECK(Checksum::Crc32C::Calculate(std::span<const uint8> {}) == 0U);
}


EBDB_TEST(Crc32cContinuesAnEarlierResult) {
	const uint32 head = Checksum::Crc32C::Calculate(BytesOf("1234"));
	Checksum::Crc32C continued = Checksum::Crc32C::Resume(head);
	continued.Add(BytesOf("56789"));
	EBDB_CHECK(continued.Get() == 0xE3069283U);
	Checksum::Crc32C empty = Checksum::Crc32C::Resume(0x12345678U);
	empty.Add(std::span<const uint8> {});
	EBDB_CHECK(empty.Get() == 0x12345678U);
}


EBDB_TEST(Crc32cChangesWithEverySingleBitFlip) {
	std::vector<uint8> data(64, uint8 {0x5A});
	const uint32 original = Checksum::Crc32C::Calculate(data);
	for (std::size_t index = 0; index < data.size(); index++) {
		for (unsigned bit = 0; bit < 8; bit++) {
			data[index] = static_cast<uint8>(data[index] ^ (1U << bit));
			EBDB_CHECK(Checksum::Crc32C::Calculate(data) != original);
			data[index] = static_cast<uint8>(data[index] ^ (1U << bit));
		}
	}
}


EBDB_TEST(TableEngineAgreesWithTheBitwiseEngine) {
	std::vector<uint8> data(300);
	for (std::size_t index = 0; index < data.size(); index++) {
		data[index] = static_cast<uint8>((index * 73U + 11U) & 0xFFU);
	}
	EBDB_CHECK(EBDB::Storage::BlockCrc::Calculate(data) == Checksum::Crc32C::Calculate(data));
	EBDB_CHECK(EBDB::Storage::BlockCrc::Calculate(BytesOf("123456789")) == 0xE3069283U);
}


int main(int argc, char** argv) {
	return EBDB::Test::RunAllTests(argc, argv);
}
