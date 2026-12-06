#include <Drivers/Memory/FlashLog/FlashLog.h>
#include "PowerCutFlash.h"
#include <array>
#include <cstddef>
#include <cstdio>
#include <vector>


// FLASHLOG_TEST_GROUPS picks the log under test: 0 is groups off, and TestFlashLogGroups.cpp builds this file with 1. Every test that is
// not about groups runs on both settings. The group tests, and the member record test, are compiled only with groups on.
#ifndef FLASHLOG_TEST_GROUPS
#define FLASHLOG_TEST_GROUPS 0
#endif


// Host tests of FlashLog over the power-cut model. The sweep cuts the power at every byte of a sequence of writes and removes, on
// both rewrite rules, three write units (1, 8 and 16) and two or three erase units. After each cut and reboot, every key reads its
// old value or its new one, and the log still takes a write. The other tests cover the recovery of a damaged record, the refusals of
// the configuration, the reserved keys and the payload bounds, and the filled log.


namespace {


int failureCount = 0;
int reportedCount = 0;


void Check(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;

		if (reportedCount < 40) {
			reportedCount++;
			std::fprintf(stderr, "TestFlashLog.cpp:%d: %s\n", line, expression);
		}
	}
}


#define FL_CHECK(condition) Check((condition), #condition, __LINE__)


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;

		if (reportedCount < 40) {
			reportedCount++;
			std::fprintf(stderr, "TestFlashLog.cpp:%d: %s is %d, expected %d\n", line, expression, static_cast<int>(actual),
				static_cast<int>(expected));
		}
	}
}


#define FL_STATUS(actual, expected) ExpectStatus((actual), (expected), #actual, __LINE__)


constexpr uint32 UnitBytes = 256;
constexpr uint32 ProgramBytes = 64;
constexpr uint32 KeyCount = 6;
constexpr uint32 SequenceLength = 60;
constexpr uint32 MaxPayloadBytes = 24;

constexpr bool GroupsOn = FLASHLOG_TEST_GROUPS != 0;
using Log = FlashLog<MaxPayloadBytes, GroupsOn>;
using Value = std::vector<uint8>;
using Reference = std::array<Value, KeyCount + 1>;


struct Config {
	RewriteRule rule;
	uint32 writeUnit;
	uint32 units;
};


// One operation of the sequence: a write of length bytes under key, or a remove of key.
struct Op {
	bool remove = false;
	uint16 key = 0;
	uint32 index = 0;
	uint32 length = 0;
};


Op MakeOp(uint32 index) {
	Op op;
	op.index = index;
	op.key = static_cast<uint16>(1 + (index * 5) % KeyCount);
	op.remove = (index % 11) == 7;
	op.length = 1 + (index * 7) % 20;
	return op;
}


// The payload of a write. Every byte is nonzero, and the bytes differ from the value of an earlier write of the same key.
Value PayloadOf(const Op& op) {
	Value bytes(op.length);
	for (uint32 index = 0; index < op.length; index++) {
		bytes[index] = static_cast<uint8>((op.index * 37 + index * 11) | 1);
	}

	return bytes;
}


Value Bytes(const char* text) {
	Value bytes;
	for (const char* position = text; *position != '\0'; position++) {
		bytes.push_back(static_cast<uint8>(*position));
	}

	return bytes;
}


ResultStatus ApplyOp(Log& log, const Op& op) {
	if (op.remove) {
		return log.Remove(op.key);
	}

	Value payload = PayloadOf(op);
	return log.Write(op.key, std::span<const uint8>(payload));
}


// Reads key into value. An absent key gives an empty value. Returns false when the read fails for any other reason.
template<typename LogType>
bool ReadKey(LogType& log, uint16 key, Value& value) {
	std::array<uint8, MaxPayloadBytes> buffer{};
	uint32 length = 0;
	ResultStatus status = log.Read(key, std::span<uint8>(buffer), length);
	value.clear();

	if (status == ResultStatus::notFound) {
		return true;
	}

	if (status != ResultStatus::ok) {
		return false;
	}

	value.assign(buffer.data(), buffer.data() + length);
	return true;
}


// Checks that the log holds the reference exactly, after a fresh Init on the part.
bool VerifyExact(PowerCutFlash& flash, const Reference& reference) {
	Log log;
	bool passed = log.Init(flash) == ResultStatus::ok;
	FL_CHECK(passed);
	FL_CHECK(flash.refusals == 0);
	passed = passed && flash.refusals == 0;

	for (uint16 key = 1; key <= KeyCount; key++) {
		Value observed;
		if (!ReadKey(log, key, observed) || observed != reference[key]) {
			passed = false;
			FL_CHECK(observed == reference[key]);
		}
	}

	return passed;
}


// After a cut and a reboot: each key reads its old value, and the key of the operation that was cut may read its new value too.
// Then the log takes one more write and remove, so a store that the cut left unusable fails here.
bool VerifyAfterCut(PowerCutFlash& flash, const Reference& before, const Reference& after, uint16 changedKey) {
	flash.Reboot();

	FL_CHECK(flash.refusals == 0);
	bool passed = flash.refusals == 0;

	Log log;
	if (log.Init(flash) != ResultStatus::ok) {
		FL_CHECK(false);
		return false;
	}

	for (uint16 key = 1; key <= KeyCount; key++) {
		Value observed;
		if (!ReadKey(log, key, observed)) {
			passed = false;
			FL_CHECK(false);
			continue;
		}

		bool oldValue = observed == before[key];
		bool newValue = key == changedKey && observed == after[key];
		if (!oldValue && !newValue) {
			passed = false;
			FL_CHECK(oldValue || newValue);
		}
	}

	Value probe = Bytes("ok");
	if (log.Write(1, std::span<const uint8>(probe)) != ResultStatus::ok) {
		passed = false;
		FL_CHECK(false);
	}

	Value readBack;
	if (!ReadKey(log, 1, readBack) || readBack != probe) {
		passed = false;
		FL_CHECK(readBack == probe);
	}

	if (log.Remove(1) != ResultStatus::ok) {
		passed = false;
		FL_CHECK(false);
	}

	return passed;
}


// What a run left behind when the power was cut in an operation: the reference before and after that operation, and its key.
struct CutRecord {
	Reference before{};
	Reference after{};
	uint16 key = 0;
};


// Runs the sequence on the part. Returns true when the power was cut during an operation, and sets record to the state before and
// after it. A run that finishes returns false, and record.before is then the final reference.
bool Simulate(PowerCutFlash& flash, CutRecord& record) {
	Log log;
	ResultStatus status = log.Init(flash);

	if (flash.IsDead()) {
		record = CutRecord();
		return true;
	}

	FL_STATUS(status, ResultStatus::ok);

	Reference reference{};
	for (uint32 index = 0; index < SequenceLength; index++) {
		Op op = MakeOp(index);
		Reference after = reference;
		after[op.key] = op.remove ? Value() : PayloadOf(op);

		ResultStatus result = ApplyOp(log, op);

		if (flash.IsDead()) {
			record.before = reference;
			record.after = after;
			record.key = op.key;
			return true;
		}

		FL_STATUS(result, ResultStatus::ok);
		reference = after;
	}

	record = CutRecord();
	record.before = reference;
	return false;
}


// Runs the sequence on a fresh part. With armed, the power is cut at cutPoint. A run that finishes gives the number of bytes the part
// programmed and erased, and the number of erases, and then its log is checked exactly against the reference.
bool RunCase(const Config& config, bool armed, uint64 cutPoint, uint64& bytes, uint32& erases) {
	PowerCutFlash flash(config.units, UnitBytes, config.writeUnit, ProgramBytes, config.rule, 12345U + static_cast<uint32>(cutPoint));
	if (armed) {
		flash.CutAt(cutPoint);
	}

	CutRecord record;
	if (Simulate(flash, record)) {
		return VerifyAfterCut(flash, record.before, record.after, record.key);
	}

	bytes = flash.BytesDone();
	erases = flash.erases;
	return VerifyExact(flash, record.before);
}


// The power is cut in the sequence, and then again in the recovery at Init, at every byte the recovery programs. The recovery must
// still leave each key old or new. The cut points of the sequence are taken every stride bytes, to keep the run short.
bool SweepRecovery(const Config& config, uint64 stride) {
	uint64 total = 0;
	uint32 erases = 0;
	if (!RunCase(config, false, 0, total, erases)) {
		return false;
	}

	bool passed = true;

	for (uint64 point = 0; point < total; point += stride) {
		PowerCutFlash outer(config.units, UnitBytes, config.writeUnit, ProgramBytes, config.rule, 777U + static_cast<uint32>(point));
		outer.CutAt(point);

		CutRecord record;
		if (!Simulate(outer, record)) {
			continue;
		}

		// The bytes that the recovery programs: a dry run of Init on a copy of the cut part.
		PowerCutFlash dry = outer;
		dry.Reboot();
		Log probe;
		FL_STATUS(probe.Init(dry), ResultStatus::ok);
		uint64 recoveryBytes = dry.BytesDone() - outer.BytesDone();

		for (uint64 inner = 0; inner < recoveryBytes; inner++) {
			PowerCutFlash again = outer;
			again.Reboot();
			again.CutAt(outer.BytesDone() + inner);

			Log recovering;
			ResultStatus status = recovering.Init(again);
			(void)status;

			if (!VerifyAfterCut(again, record.before, record.after, record.key)) {
				passed = false;
				std::fprintf(stderr, "  recovery cut at byte %lu after cut %lu, write unit %lu, units %lu\n",
					static_cast<unsigned long>(inner), static_cast<unsigned long>(point),
					static_cast<unsigned long>(config.writeUnit), static_cast<unsigned long>(config.units));
			}
		}
	}

	return passed;
}


// The recovery of an unfinished copy is interrupted at each of its bytes, on three configurations.
void TestRecoveryInterrupted() {
	Config narrow{};
	narrow.rule = RewriteRule::clearBits;
	narrow.writeUnit = 1;
	narrow.units = 2;
	FL_CHECK(SweepRecovery(narrow, 24));

	Config padded{};
	padded.rule = RewriteRule::once;
	padded.writeUnit = 8;
	padded.units = 3;
	FL_CHECK(SweepRecovery(padded, 24));

	Config sixteen{};
	sixteen.rule = RewriteRule::once;
	sixteen.writeUnit = 16;
	sixteen.units = 2;
	FL_CHECK(SweepRecovery(sixteen, 24));
}


// Sweeps the power cut over every byte of the sequence of one configuration. The sequence without a cut must compact, so the erase
// units are all used.
bool SweepConfig(const Config& config) {
	uint64 total = 0;
	uint32 erases = 0;
	bool passed = RunCase(config, false, 0, total, erases);

	FL_CHECK(erases >= 4);

	for (uint64 point = 0; point < total; point++) {
		uint64 unusedBytes = 0;
		uint32 unusedErases = 0;

		if (!RunCase(config, true, point, unusedBytes, unusedErases)) {
			passed = false;
			std::fprintf(stderr, "  cut at byte %lu of %lu, rule %d, write unit %lu, units %lu\n",
				static_cast<unsigned long>(point), static_cast<unsigned long>(total), static_cast<int>(config.rule),
				static_cast<unsigned long>(config.writeUnit), static_cast<unsigned long>(config.units));
		}
	}

	return passed;
}


// Every power-cut point, on both rewrite rules, the three write units and two or three erase units.
void TestPowerCutSweep() {
	const uint32 writeUnits[] = {1, 8, 16};
	const RewriteRule rules[] = {RewriteRule::clearBits, RewriteRule::once};

	for (uint32 units = 2; units <= 3; units++) {
		for (uint32 writeUnit : writeUnits) {
			for (RewriteRule rule : rules) {
				Config config{};
				config.rule = rule;
				config.writeUnit = writeUnit;
				config.units = units;
				SweepConfig(config);
			}
		}
	}
}


// A record whose marker is corrupted ends the scan of its unit. The records before it stay, and the one after it is not visible. The
// next write compacts first, so the log is usable.
void TestBrokenHeaderMidUnit() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 7U);

	{
		Log log;
		FL_STATUS(log.Init(flash), ResultStatus::ok);
		FL_STATUS(log.Write(1, Bytes("AAAA")), ResultStatus::ok);
		FL_STATUS(log.Write(2, Bytes("BBBB")), ResultStatus::ok);
		FL_STATUS(log.Write(1, Bytes("CCCC")), ResultStatus::ok);
	}

	// The third record starts at 40 (a header of 8, a copy-complete record of 8, and two records of 12 bytes). Its marker is at 46.
	flash.Poke(40 + 6, 0x00);
	flash.Reboot();

	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);

	Value value;
	FL_CHECK(ReadKey(log, 1, value) && value == Bytes("AAAA"));
	FL_CHECK(ReadKey(log, 2, value) && value == Bytes("BBBB"));

	FL_STATUS(log.Write(3, Bytes("DDDD")), ResultStatus::ok);
	FL_CHECK(ReadKey(log, 3, value) && value == Bytes("DDDD"));
	FL_CHECK(ReadKey(log, 1, value) && value == Bytes("AAAA"));
	FL_CHECK(ReadKey(log, 2, value) && value == Bytes("BBBB"));
	FL_CHECK(flash.erases >= 2);
}


// A record whose CRC fails is skipped: the record before it is the latest valid value of its key, and the log goes on after it.
void TestDamagedRecordSkipped() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 9U);

	{
		Log log;
		FL_STATUS(log.Init(flash), ResultStatus::ok);
		FL_STATUS(log.Write(1, Bytes("AAAA")), ResultStatus::ok);
		FL_STATUS(log.Write(2, Bytes("BBBB")), ResultStatus::ok);
		FL_STATUS(log.Write(1, Bytes("CCCC")), ResultStatus::ok);
	}

	// The payload of the third record is at 48, after its header at 40.
	flash.Poke(40 + 8, 0x00);
	flash.Reboot();

	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);

	Value value;
	FL_CHECK(ReadKey(log, 1, value) && value == Bytes("AAAA"));
	FL_CHECK(ReadKey(log, 2, value) && value == Bytes("BBBB"));

	FL_STATUS(log.Write(3, Bytes("DD")), ResultStatus::ok);
	FL_CHECK(ReadKey(log, 3, value) && value == Bytes("DD"));
	FL_CHECK(ReadKey(log, 1, value) && value == Bytes("AAAA"));
}


// A payload bound of MaxPayload fits when the header, the copy-complete record and one such record fill an erase unit exactly.
// One byte more does not fit, and Init refuses it.
void TestRecordDoesNotFit() {
	PowerCutFlash fitting(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 3U);
	FlashLog<232> fits;
	FL_STATUS(fits.Init(fitting), ResultStatus::ok);

	PowerCutFlash tooBig(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 3U);
	FlashLog<233> notFits;
	FL_STATUS(notFits.Init(tooBig), ResultStatus::invalidParameter);

	// With a write unit of 16 the record is padded to 16, so 216 bytes fit and 217 do not.
	PowerCutFlash paddedFits(2, UnitBytes, 16, ProgramBytes, RewriteRule::once, 3U);
	FlashLog<216> paddedOk;
	FL_STATUS(paddedOk.Init(paddedFits), ResultStatus::ok);

	PowerCutFlash paddedTooBig(2, UnitBytes, 16, ProgramBytes, RewriteRule::once, 3U);
	FlashLog<217> paddedNotOk;
	FL_STATUS(paddedNotOk.Init(paddedTooBig), ResultStatus::invalidParameter);
}


RawFlashGeometry ValidGeometry() {
	RawFlashGeometry geometry;
	geometry.capacity = 512;
	geometry.addressUnit = 1;
	geometry.programSize = 64;
	geometry.eraseSize = 256;
	geometry.writeUnit = 1;
	geometry.rewrite = RewriteRule::clearBits;
	return geometry;
}


// The configuration the log refuses: an empty part, a single unit, a capacity that is not whole units, an address unit that is not a
// byte, a missing program or erase unit, and write units that are not a power of two up to 16, or that do not divide the units.
void TestConfigurationRefused() {
	PowerCutFlash empty(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	RawFlashGeometry zero = ValidGeometry();
	zero.capacity = 0;
	empty.OverrideGeometry(zero);
	Log emptyLog;
	FL_STATUS(emptyLog.Init(empty), ResultStatus::noInit);

	RawFlashGeometry single = ValidGeometry();
	single.capacity = 256;
	PowerCutFlash oneUnit(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	oneUnit.OverrideGeometry(single);
	Log singleLog;
	FL_STATUS(singleLog.Init(oneUnit), ResultStatus::invalidParameter);

	RawFlashGeometry partial = ValidGeometry();
	partial.capacity = 600;
	PowerCutFlash notWhole(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	notWhole.OverrideGeometry(partial);
	Log partialLog;
	FL_STATUS(partialLog.Init(notWhole), ResultStatus::invalidParameter);

	RawFlashGeometry nibble = ValidGeometry();
	nibble.addressUnit = 4;
	PowerCutFlash addressed(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	addressed.OverrideGeometry(nibble);
	Log addressedLog;
	FL_STATUS(addressedLog.Init(addressed), ResultStatus::invalidParameter);

	RawFlashGeometry noProgram = ValidGeometry();
	noProgram.programSize = 0;
	PowerCutFlash unprogrammed(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	unprogrammed.OverrideGeometry(noProgram);
	Log unprogrammedLog;
	FL_STATUS(unprogrammedLog.Init(unprogrammed), ResultStatus::invalidParameter);

	const uint32 badWriteUnits[] = {0, 3, 32};
	for (uint32 writeUnit : badWriteUnits) {
		RawFlashGeometry geometry = ValidGeometry();
		geometry.writeUnit = writeUnit;
		PowerCutFlash part(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
		part.OverrideGeometry(geometry);
		Log log;
		FL_STATUS(log.Init(part), ResultStatus::invalidParameter);
	}

	RawFlashGeometry misaligned = ValidGeometry();
	misaligned.writeUnit = 16;
	misaligned.programSize = 24;
	PowerCutFlash programMismatch(2, UnitBytes, 16, ProgramBytes, RewriteRule::once, 1U);
	programMismatch.OverrideGeometry(misaligned);
	Log mismatchLog;
	FL_STATUS(mismatchLog.Init(programMismatch), ResultStatus::invalidParameter);
}


// The reserved keys are refused by every call that names a key, and the first key below them is an ordinary key.
void TestReservedKeysRefused() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 5U);
	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);

	const uint16 reserved[] = {0xFFF0, 0xFFF1, 0xFFFF};
	Value payload = Bytes("x");
	for (uint16 key : reserved) {
		FL_STATUS(log.Write(key, std::span<const uint8>(payload)), ResultStatus::invalidParameter);
		FL_STATUS(log.Remove(key), ResultStatus::invalidParameter);

		std::array<uint8, MaxPayloadBytes> buffer{};
		uint32 length = 0;
		FL_STATUS(log.Read(key, std::span<uint8>(buffer), length), ResultStatus::invalidParameter);
	}

	FL_STATUS(log.Write(0xFFEF, std::span<const uint8>(payload)), ResultStatus::ok);
}


// A payload holds 1 to MaxPayload bytes. An empty payload is refused, as is one byte more than the bound.
void TestPayloadBounds() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 5U);
	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);

	Value empty;
	FL_STATUS(log.Write(1, std::span<const uint8>(empty)), ResultStatus::invalidParameter);

	Value tooLong(MaxPayloadBytes + 1, 0x42);
	FL_STATUS(log.Write(1, std::span<const uint8>(tooLong)), ResultStatus::invalidParameter);

	Value largest(MaxPayloadBytes, 0x42);
	FL_STATUS(log.Write(1, std::span<const uint8>(largest)), ResultStatus::ok);

	std::array<uint8, MaxPayloadBytes + 1> buffer{};
	uint32 length = 0;
	FL_STATUS(log.Read(1, std::span<uint8>(buffer), length), ResultStatus::ok);
	FL_CHECK(length == MaxPayloadBytes);
}


// Every call before Init is noInit, so a log that was never attached cannot write.
void TestNoInitBeforeInit() {
	Log log;
	Value payload = Bytes("x");
	std::array<uint8, MaxPayloadBytes> buffer{};
	uint32 length = 0;

	FL_STATUS(log.Write(1, std::span<const uint8>(payload)), ResultStatus::noInit);
	FL_STATUS(log.Read(1, std::span<uint8>(buffer), length), ResultStatus::noInit);
	FL_STATUS(log.Remove(1), ResultStatus::noInit);
	auto ignore = [](uint16 key, std::span<const uint8> value) {
		(void)key;
		(void)value;
	};
	ResultStatus forEachStatus = log.ForEach(ignore);
	FL_STATUS(forEachStatus, ResultStatus::noInit);
	FL_STATUS(log.Format(), ResultStatus::noInit);
}


// With eight 28-byte records in a unit of 256 bytes, a ninth key does not fit even after a compaction: the write is filled, and the
// keys already stored stay. Removing one key makes room for the new one.
void TestFilledLog() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 11U);
	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);

	Value payload(20, 0x33);
	for (uint16 key = 1; key <= 8; key++) {
		payload[0] = static_cast<uint8>(key);
		FL_STATUS(log.Write(key, std::span<const uint8>(payload)), ResultStatus::ok);
	}

	FL_STATUS(log.Write(9, std::span<const uint8>(payload)), ResultStatus::filled);

	Value value;
	for (uint16 key = 1; key <= 8; key++) {
		FL_CHECK(ReadKey(log, key, value) && value.size() == 20 && value[0] == key);
	}

	FL_CHECK(ReadKey(log, 9, value) && value.empty());

	FL_STATUS(log.Remove(1), ResultStatus::ok);
	FL_STATUS(log.Write(9, std::span<const uint8>(payload)), ResultStatus::ok);
	FL_CHECK(ReadKey(log, 9, value) && value.size() == 20);
	FL_CHECK(ReadKey(log, 1, value) && value.empty());
	FL_CHECK(ReadKey(log, 8, value) && value.size() == 20 && value[0] == 8);
}


// ForEach calls back once for each live key with its latest value, and the removed key is not called back. Format then empties the
// log, and the empty log survives a reboot.
void TestForEachAndFormat() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 13U);
	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);

	Value first = Bytes("A1");
	Value second = Bytes("B1");
	Value third = Bytes("C1");
	Value secondAgain = Bytes("B2");
	FL_STATUS(log.Write(1, std::span<const uint8>(first)), ResultStatus::ok);
	FL_STATUS(log.Write(2, std::span<const uint8>(second)), ResultStatus::ok);
	FL_STATUS(log.Write(3, std::span<const uint8>(third)), ResultStatus::ok);
	FL_STATUS(log.Write(2, std::span<const uint8>(secondAgain)), ResultStatus::ok);
	FL_STATUS(log.Remove(3), ResultStatus::ok);

	uint32 visits = 0;
	bool sawFirst = false;
	bool sawSecond = false;
	auto collect = [&](uint16 key, std::span<const uint8> value) {
		visits++;
		if (key == 1 && value.size() == 2 && value[0] == 'A' && value[1] == '1') {
			sawFirst = true;
		}

		if (key == 2 && value.size() == 2 && value[0] == 'B' && value[1] == '2') {
			sawSecond = true;
		}
	};
	ResultStatus collectStatus = log.ForEach(collect);
	FL_STATUS(collectStatus, ResultStatus::ok);
	FL_CHECK(visits == 2);
	FL_CHECK(sawFirst);
	FL_CHECK(sawSecond);

	FL_STATUS(log.Format(), ResultStatus::ok);

	Value value;
	FL_CHECK(ReadKey(log, 1, value) && value.empty());
	FL_CHECK(ReadKey(log, 2, value) && value.empty());

	flash.Reboot();
	Log reopened;
	FL_STATUS(reopened.Init(flash), ResultStatus::ok);
	uint32 remaining = 0;
	auto count = [&](uint16 key, std::span<const uint8> payload) {
		(void)key;
		(void)payload;
		remaining++;
	};
	ResultStatus countStatus = reopened.ForEach(count);
	FL_STATUS(countStatus, ResultStatus::ok);
	FL_CHECK(remaining == 0);
}


#if FLASHLOG_TEST_GROUPS


// The payloads of a group. Record i takes key + i, and the bytes of each record differ from the bytes of the others.
struct GroupSource {
	uint16 key = 1;
	std::vector<Value> values;


	Log::GroupItem operator()(uint32 index) const {
		Log::GroupItem item;
		item.key = static_cast<uint16>(key + index);
		item.payload = std::span<const uint8>(values[index]);
		return item;
	}
};


GroupSource MakeGroup(uint32 count, uint32 length) {
	GroupSource source;
	for (uint32 index = 0; index < count; index++) {
		Value bytes(length);
		for (uint32 at = 0; at < length; at++) {
			bytes[at] = static_cast<uint8>(((index + 3) * 53 + at * 29) | 1);
		}

		source.values.push_back(bytes);
	}

	return source;
}


// A fresh part for a configuration. Its cut erases use a fixed seed.
PowerCutFlash MakeFlash(const Config& config) {
	return PowerCutFlash(config.units, UnitBytes, config.writeUnit, ProgramBytes, config.rule, 4242U);
}


// Overwrites key 1 count times with eight-byte values, so the unit fills with stale records while the live set stays one record. Sets
// reference to the value of every key after them.
bool Prefill(Log& log, uint32 count, Reference& reference) {
	reference = Reference{};
	for (uint32 index = 0; index < count; index++) {
		Value value(8, static_cast<uint8>(0x30 + index));
		if (log.Write(1, std::span<const uint8>(value)) != ResultStatus::ok) {
			return false;
		}

		reference[1] = value;
	}

	return true;
}


// The state of the keys after the group: its keys hold the new payloads, and every other key keeps its value.
Reference GroupAfter(const Reference& before, const GroupSource& source, uint32 count) {
	Reference after = before;
	for (uint32 index = 0; index < count; index++) {
		after[source.key + index] = source.values[index];
	}

	return after;
}


// After a reboot, every key of the log reads the whole old state or the whole new state, and the log takes a write.
bool VerifyWholeState(PowerCutFlash& flash, const Reference& before, const Reference& after) {
	flash.Reboot();

	Log log;
	if (log.Init(flash) != ResultStatus::ok) {
		FL_CHECK(false);
		return false;
	}

	bool allOld = true;
	bool allNew = true;
	for (uint16 key = 1; key <= KeyCount; key++) {
		Value observed;
		if (!ReadKey(log, key, observed)) {
			FL_CHECK(false);
			return false;
		}

		allOld = allOld && observed == before[key];
		allNew = allNew && observed == after[key];
	}

	FL_CHECK(allOld || allNew);

	Value probe = Bytes("ok");
	FL_STATUS(log.Write(1, std::span<const uint8>(probe)), ResultStatus::ok);

	Value readBack;
	FL_CHECK(ReadKey(log, 1, readBack) && readBack == probe);
	FL_CHECK(flash.refusals == 0);
	return allOld || allNew;
}


struct GroupRun {
	uint64 bytes = 0;
	uint32 erases = 0;
	bool cut = false;
	ResultStatus status = ResultStatus::ok;
};


// Prefills the log, then writes a group of count records of length bytes. With armed, the power is cut cut bytes into the group write.
// The states before and after the group are set, so a caller can check the state after a cut.
GroupRun RunGroup(PowerCutFlash& flash, uint32 prefill, uint32 count, uint32 length, bool armed, uint64 cut, Reference& before,
	Reference& after) {
	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);
	FL_CHECK(Prefill(log, prefill, before));

	GroupSource source = MakeGroup(count, length);
	after = GroupAfter(before, source, count);

	uint64 start = flash.BytesDone();
	uint32 erasesBefore = flash.erases;
	if (armed) {
		flash.CutAt(start + cut);
	}

	GroupRun run;
	run.status = log.WriteGroup(count, source);
	run.cut = flash.IsDead();
	run.bytes = flash.BytesDone() - start;
	run.erases = flash.erases - erasesBefore;
	return run;
}


// Cuts the power at every byte of one group write, after prefill writes. The group with no cut must be exact, and it erases a unit
// exactly when expectErase says. After each cut the whole state is old or new.
bool SweepGroup(const Config& config, uint32 prefill, uint32 count, uint32 length, bool expectErase) {
	PowerCutFlash measured = MakeFlash(config);
	Reference before{};
	Reference after{};
	GroupRun full = RunGroup(measured, prefill, count, length, false, 0, before, after);
	FL_STATUS(full.status, ResultStatus::ok);
	FL_CHECK(!full.cut);
	FL_CHECK((full.erases > 0) == expectErase);

	bool passed = full.status == ResultStatus::ok && VerifyExact(measured, after);

	for (uint64 cut = 0; cut < full.bytes; cut++) {
		PowerCutFlash flash = MakeFlash(config);
		Reference cutBefore{};
		Reference cutAfter{};
		GroupRun run = RunGroup(flash, prefill, count, length, true, cut, cutBefore, cutAfter);
		FL_CHECK(run.cut);

		if (!VerifyWholeState(flash, cutBefore, cutAfter)) {
			passed = false;
			std::fprintf(stderr, "  group cut at byte %lu of %lu, count %lu, length %lu, rule %d, write unit %lu\n",
				static_cast<unsigned long>(cut), static_cast<unsigned long>(full.bytes), static_cast<unsigned long>(count),
				static_cast<unsigned long>(length), static_cast<int>(config.rule), static_cast<unsigned long>(config.writeUnit));
		}
	}

	return passed;
}


// Groups of 1, 2, 3 and 5 records that fit without a compaction, and a group of 6 records of MaxPayload bytes after 14 overwrites, which
// fill the unit to 240 bytes and so need a compaction. The live set after the compaction is one record, so the group fits it. The keys of
// a group are 1 to count. On both rewrite rules and the three write units, every power-cut point of each group is swept.
void TestGroupPowerCutSweep() {
	const uint32 writeUnits[] = {1, 8, 16};
	const RewriteRule rules[] = {RewriteRule::clearBits, RewriteRule::once};

	for (RewriteRule rule : rules) {
		for (uint32 writeUnit : writeUnits) {
			Config config{};
			config.rule = rule;
			config.writeUnit = writeUnit;
			config.units = 2;

			FL_CHECK(SweepGroup(config, 1, 1, 5, false));
			FL_CHECK(SweepGroup(config, 1, 2, 5, false));
			FL_CHECK(SweepGroup(config, 1, 3, 5, false));
			FL_CHECK(SweepGroup(config, 1, 5, MaxPayloadBytes, false));
			FL_CHECK(SweepGroup(config, 14, KeyCount, MaxPayloadBytes, true));
		}
	}
}


// A group of one record is the bytes of a Write: the same sequence of single writes and of one-record groups leaves the same bytes on
// the part, through compactions too.
void TestGroupOfOneIsWriteBytes() {
	const uint32 writeUnits[] = {1, 8, 16};
	const RewriteRule rules[] = {RewriteRule::clearBits, RewriteRule::once};

	for (RewriteRule rule : rules) {
		for (uint32 writeUnit : writeUnits) {
			Config config{};
			config.rule = rule;
			config.writeUnit = writeUnit;
			config.units = 2;

			PowerCutFlash single = MakeFlash(config);
			PowerCutFlash grouped = MakeFlash(config);
			Log singleLog;
			Log groupLog;
			FL_STATUS(singleLog.Init(single), ResultStatus::ok);
			FL_STATUS(groupLog.Init(grouped), ResultStatus::ok);

			for (uint32 index = 0; index < SequenceLength; index++) {
				Op op = MakeOp(index);
				if (op.remove) {
					continue;
				}

				Value payload = PayloadOf(op);
				FL_STATUS(singleLog.Write(op.key, std::span<const uint8>(payload)), ResultStatus::ok);

				GroupSource one;
				one.key = op.key;
				one.values.push_back(payload);
				FL_STATUS(groupLog.WriteGroup(1, one), ResultStatus::ok);
			}

			FL_CHECK(single.erases > 0);
			FL_CHECK(single.erases == grouped.erases);
			for (uint32 address = 0; address < config.units * UnitBytes; address++) {
				FL_CHECK(single.Peek(address) == grouped.Peek(address));
			}
		}
	}
}


// Seven records of MaxPayload bytes fill 224 of the 240 bytes a unit keeps after its header and copy-complete record, so they fit an
// empty unit. Eight do not, and are refused with filled before anything is written, with or without live records.
void TestGroupFitBound() {
	Config config{};
	config.rule = RewriteRule::clearBits;
	config.writeUnit = 1;
	config.units = 2;

	PowerCutFlash fitting = MakeFlash(config);
	Log fits;
	FL_STATUS(fits.Init(fitting), ResultStatus::ok);
	FL_STATUS(fits.WriteGroup(7, MakeGroup(7, MaxPayloadBytes)), ResultStatus::ok);

	Value value;
	FL_CHECK(ReadKey(fits, 7, value) && value.size() == MaxPayloadBytes);

	PowerCutFlash refused = MakeFlash(config);
	Log tight;
	FL_STATUS(tight.Init(refused), ResultStatus::ok);
	FL_STATUS(tight.Write(1, Bytes("AAAA")), ResultStatus::ok);

	uint64 before = refused.BytesDone();
	uint32 erasesBefore = refused.erases;
	FL_STATUS(tight.WriteGroup(8, MakeGroup(8, MaxPayloadBytes)), ResultStatus::filled);
	FL_CHECK(refused.BytesDone() == before);
	FL_CHECK(refused.erases == erasesBefore);
	FL_CHECK(ReadKey(tight, 1, value) && value == Bytes("AAAA"));
	FL_CHECK(ReadKey(tight, 2, value) && value.empty());
}


// A group is refused with invalidParameter when it has no records, when a key is reserved, and when a payload is empty or longer than
// MaxPayload. A refused group writes nothing.
void TestGroupRefusals() {
	Config config{};
	config.rule = RewriteRule::clearBits;
	config.writeUnit = 1;
	config.units = 2;

	PowerCutFlash flash = MakeFlash(config);
	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);
	uint64 start = flash.BytesDone();
	uint32 erasesBefore = flash.erases;

	Value payload = Bytes("xy");
	Value longValue(MaxPayloadBytes + 1, 0x42);

	auto none = [](uint32 index) -> Log::GroupItem {
		(void)index;
		return Log::GroupItem();
	};
	FL_STATUS(log.WriteGroup(0, none), ResultStatus::invalidParameter);

	auto reserved = [&payload](uint32 index) -> Log::GroupItem {
		Log::GroupItem item;
		item.key = index == 0 ? static_cast<uint16>(1) : static_cast<uint16>(0xFFF0);
		item.payload = std::span<const uint8>(payload);
		return item;
	};
	FL_STATUS(log.WriteGroup(2, reserved), ResultStatus::invalidParameter);

	auto empty = [](uint32 index) -> Log::GroupItem {
		Log::GroupItem item;
		item.key = static_cast<uint16>(1 + index);
		return item;
	};
	FL_STATUS(log.WriteGroup(2, empty), ResultStatus::invalidParameter);

	auto tooLong = [&longValue](uint32 index) -> Log::GroupItem {
		Log::GroupItem item;
		item.key = static_cast<uint16>(1 + index);
		item.payload = std::span<const uint8>(longValue);
		return item;
	};
	FL_STATUS(log.WriteGroup(2, tooLong), ResultStatus::invalidParameter);

	FL_CHECK(flash.BytesDone() == start);
	FL_CHECK(flash.erases == erasesBefore);
}


// A group with a damaged middle record is dropped whole, with the records after it. The keys keep their values from before the group,
// and the log goes on taking writes.
void TestDamagedGroupDropped() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 9U);

	{
		Log log;
		FL_STATUS(log.Init(flash), ResultStatus::ok);
		FL_STATUS(log.Write(1, Bytes("AAAA")), ResultStatus::ok);
		FL_STATUS(log.Write(2, Bytes("BBBB")), ResultStatus::ok);
		FL_STATUS(log.Write(3, Bytes("CCCC")), ResultStatus::ok);

		GroupSource group;
		group.values.push_back(Bytes("XXXX"));
		group.values.push_back(Bytes("YYYY"));
		group.values.push_back(Bytes("ZZZZ"));
		FL_STATUS(log.WriteGroup(3, group), ResultStatus::ok);
	}

	// The records of the group start at 52, 64 and 76, and the payload of the middle one is at 72.
	flash.Poke(72, 0x00);
	flash.Reboot();

	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);

	Value value;
	FL_CHECK(ReadKey(log, 1, value) && value == Bytes("AAAA"));
	FL_CHECK(ReadKey(log, 2, value) && value == Bytes("BBBB"));
	FL_CHECK(ReadKey(log, 3, value) && value == Bytes("CCCC"));

	FL_STATUS(log.Write(4, Bytes("DD")), ResultStatus::ok);
	FL_CHECK(ReadKey(log, 4, value) && value == Bytes("DD"));
	FL_CHECK(ReadKey(log, 1, value) && value == Bytes("AAAA"));
}


// A group whose second record is refused by the part fails midway. The group is never seen: the next Write compacts, and after a
// reboot the keys hold their values from before the group and the write.
void TestFailedGroupNeverSeen() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 15U);

	{
		Log log;
		FL_STATUS(log.Init(flash), ResultStatus::ok);
		FL_STATUS(log.Write(1, Bytes("AAAA")), ResultStatus::ok);
		FL_STATUS(log.Write(2, Bytes("BBBB")), ResultStatus::ok);

		// The records of the group start at 40 and 52. A zero byte in the second header makes the part refuse its program.
		flash.Poke(52, 0x00);

		GroupSource group;
		group.values.push_back(Bytes("XXXX"));
		group.values.push_back(Bytes("YYYY"));
		group.values.push_back(Bytes("ZZZZ"));
		FL_STATUS(log.WriteGroup(3, group), ResultStatus::writeError);
		FL_STATUS(log.Write(4, Bytes("DDDD")), ResultStatus::ok);
	}

	flash.Reboot();

	Log log;
	FL_STATUS(log.Init(flash), ResultStatus::ok);

	Value value;
	FL_CHECK(ReadKey(log, 1, value) && value == Bytes("AAAA"));
	FL_CHECK(ReadKey(log, 2, value) && value == Bytes("BBBB"));
	FL_CHECK(ReadKey(log, 3, value) && value.empty());
	FL_CHECK(ReadKey(log, 4, value) && value == Bytes("DDDD"));
}


// A log with groups on writes a group of two, so the first of its records has the member marker. A log with groups off reads that
// record as broken: it closes the unit there, so the record before the group stays visible and the group does not.
void TestMemberRecordBrokenWhenGroupsOff() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 11U);

	{
		FlashLog<MaxPayloadBytes, true> writer;
		FL_STATUS(writer.Init(flash), ResultStatus::ok);
		FL_STATUS(writer.Write(1, Bytes("AAAA")), ResultStatus::ok);

		GroupSource group;
		group.key = 2;
		group.values.push_back(Bytes("XXXX"));
		group.values.push_back(Bytes("YYYY"));
		FL_STATUS(writer.WriteGroup(2, group), ResultStatus::ok);
	}

	flash.Reboot();

	FlashLog<MaxPayloadBytes, false> reader;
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


#endif


// The layout helpers that FlashEeprom sizes its groups by: the padded record size, and the room of an erase unit after its header and
// its copy-complete record.
void TestLayoutHelpers() {
	FL_CHECK(Log::RecordBytes(20, 8) == 32);
	FL_CHECK(Log::RecordBytes(0, 1) == 8);
	FL_CHECK(Log::RecordBytes(4, 16) == 16);

	RawFlashGeometry geometry = ValidGeometry();
	FL_CHECK(Log::UnitRoom(geometry) == 240);

	geometry.writeUnit = 16;
	FL_CHECK(Log::UnitRoom(geometry) == 224);

	geometry.writeUnit = 0;
	FL_CHECK(Log::UnitRoom(geometry) == 0);
}


} // namespace


int main() {
	TestPowerCutSweep();
	TestRecoveryInterrupted();
	TestBrokenHeaderMidUnit();
	TestDamagedRecordSkipped();
	TestRecordDoesNotFit();
	TestConfigurationRefused();
	TestReservedKeysRefused();
	TestPayloadBounds();
	TestNoInitBeforeInit();
	TestFilledLog();
	TestForEachAndFormat();
#if FLASHLOG_TEST_GROUPS
	TestGroupPowerCutSweep();
	TestGroupOfOneIsWriteBytes();
	TestGroupFitBound();
	TestGroupRefusals();
	TestDamagedGroupDropped();
	TestFailedGroupNeverSeen();
	TestMemberRecordBrokenWhenGroupsOff();
#endif
	TestLayoutHelpers();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashLog: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashLog: all checks passed\n");
	return 0;
}
