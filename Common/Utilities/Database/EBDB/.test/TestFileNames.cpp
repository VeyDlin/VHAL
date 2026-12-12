#include <Utilities/Database/EBDB/Storage/FileNames.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "EBDBTestRunner.h"


namespace {


std::string SegmentText(uint64 sequence) {
	const std::optional<EBDB::Storage::FileName> name = EBDB::Storage::SegmentFileName(sequence);
	if (!name) {
		return std::string("<none>");
	}
	return std::string(name->Text());
}


}  // namespace


EBDB_TEST(SegmentNamesAreBase36WithDigitsThenLetters) {
	EBDB_CHECK(SegmentText(0) == "S0000000.EBD");
	EBDB_CHECK(SegmentText(1) == "S0000001.EBD");
	EBDB_CHECK(SegmentText(9) == "S0000009.EBD");
	EBDB_CHECK(SegmentText(10) == "S000000A.EBD");
	EBDB_CHECK(SegmentText(35) == "S000000Z.EBD");
	EBDB_CHECK(SegmentText(36) == "S0000010.EBD");
	EBDB_CHECK(SegmentText(EBDB::Storage::MaximumSegmentSequence) == "SZZZZZZZ.EBD");
}


EBDB_TEST(SegmentNamesRefuseSequencesBeyondSevenDigits) {
	EBDB_CHECK(!EBDB::Storage::SegmentFileName(EBDB::Storage::MaximumSegmentSequence + 1).has_value());
	EBDB_CHECK(EBDB::Storage::MaximumSegmentSequence == 36ULL * 36 * 36 * 36 * 36 * 36 * 36 - 1);
}


EBDB_TEST(SegmentNamesParseBackToTheirSequence) {
	const uint64 samples[] = {0, 1, 35, 36, 1000, 123456789ULL, EBDB::Storage::MaximumSegmentSequence};
	for (const uint64 sequence : samples) {
		const std::optional<EBDB::Storage::FileName> name = EBDB::Storage::SegmentFileName(sequence);
		EBDB_CHECK(name.has_value());
		if (name) {
			EBDB_CHECK(EBDB::Storage::ParseSegmentFileName(name->Text()) == sequence);
		}
	}
}


EBDB_TEST(MalformedSegmentNamesDoNotParse) {
	EBDB_CHECK(!EBDB::Storage::ParseSegmentFileName("s0000000.EBD"));
	EBDB_CHECK(!EBDB::Storage::ParseSegmentFileName("S000000.EBD"));
	EBDB_CHECK(!EBDB::Storage::ParseSegmentFileName("S0000000.EBX"));
	EBDB_CHECK(!EBDB::Storage::ParseSegmentFileName("S000000!.EBD"));
	EBDB_CHECK(!EBDB::Storage::ParseSegmentFileName("S000000a.EBD"));
	EBDB_CHECK(!EBDB::Storage::ParseSegmentFileName("ANCHOR0.EBD"));
}


EBDB_TEST(AnchorNamesAreTheTwoAlternatingFiles) {
	EBDB_CHECK(EBDB::Storage::AnchorFileName(0).Text() == "ANCHOR0.EBD");
	EBDB_CHECK(EBDB::Storage::AnchorFileName(1).Text() == "ANCHOR1.EBD");
	EBDB_CHECK(EBDB::Storage::AnchorFileName(0).Text().size() <= 12);
}


EBDB_TEST(JoinedPathsSeparateDirectoryAndName) {
	EBDB_CHECK(EBDB::Storage::JoinPath("DB", "S0000001.EBD").Text() == "DB/S0000001.EBD");
	EBDB_CHECK(EBDB::Storage::JoinPath("", "ANCHOR0.EBD").Text() == "ANCHOR0.EBD");
}


int main(int argc, char** argv) {
	return EBDB::Test::RunAllTests(argc, argv);
}
