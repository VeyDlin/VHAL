#include <Drivers/Memory/FlashLog/FlashGroupLog.h>
#include <Drivers/Memory/FlashLog/FlashLog.h>
#include "FlashLogScenarios.h"
#include <cstdio>
#include <span>


// Host tests of FlashLog over the power-cut model. The single-record scenarios of FlashLogScenarios.h run on it, and the member record
// test checks that a plain log reads the member record of a group as broken. The group tests are in TestFlashGroupLog.cpp.

using namespace FlashLogScenario;


namespace {


// A group of two records is written by a FlashGroupLog. Its first record has the member marker, and a plain FlashLog reads that record as
// broken: it closes the unit there, so the record before the group stays visible and the group does not.
void TestMemberRecordBrokenInPlainLog() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 11U);

	{
		FlashGroupLog<MaxPayloadBytes> writer;
		FL_STATUS(writer.Init(flash), ResultStatus::ok);
		FL_STATUS(writer.Write(1, Bytes("AAAA")), ResultStatus::ok);

		Value first = Bytes("XXXX");
		Value second = Bytes("YYYY");
		auto group = [&first, &second](uint32 index) -> FlashGroupLog<MaxPayloadBytes>::GroupItem {
			FlashGroupLog<MaxPayloadBytes>::GroupItem item;
			item.key = static_cast<uint16>(2 + index);
			item.payload = std::span<const uint8>(index == 0 ? first : second);
			return item;
		};
		FL_STATUS(writer.WriteGroup(2, group), ResultStatus::ok);
	}

	flash.Reboot();

	FlashLog<MaxPayloadBytes> reader;
	FL_STATUS(reader.Init(flash), ResultStatus::ok);

	Value value;
	FL_CHECK(ReadKey(reader, 1, value) && value == Bytes("AAAA"));
	FL_CHECK(ReadKey(reader, 2, value) && value.empty());
	FL_CHECK(ReadKey(reader, 3, value) && value.empty());

	FL_STATUS(reader.Write(4, Bytes("DDDD")), ResultStatus::ok);
	FL_CHECK(ReadKey(reader, 4, value) && value == Bytes("DDDD"));
	FL_CHECK(ReadKey(reader, 1, value) && value == Bytes("AAAA"));
	FL_CHECK(ReadKey(reader, 2, value) && value.empty());
}


} // namespace


int main() {
	RunSingleRecordScenarios<FlashLog>();
	TestMemberRecordBrokenInPlainLog();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashLog: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashLog: all checks passed\n");
	return 0;
}
