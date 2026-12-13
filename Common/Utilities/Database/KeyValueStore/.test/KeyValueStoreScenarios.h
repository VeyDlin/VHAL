#pragma once
#include "PowerCutFlash.h"
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>
#include <vector>


#define KEY_VALUE_STORE_CHECK(condition) ::KeyValueStoreScenario::Check((condition), #condition, __FILE__, __LINE__)
#define KEY_VALUE_STORE_STATUS(actual, expected) ::KeyValueStoreScenario::ExpectStatus((actual), (expected), #actual, __FILE__, __LINE__)


// The single-record scenarios of the key-value store. TestKeyValueStore.cpp runs them on KeyValueStore. The scenarios cut the power at every byte of
// a sequence of writes and removes, on both rewrite rules, three write units (1, 8 and 16) and two or three erase units. After each cut
// and reboot, every key reads its old value or its new one, and the store still takes a write. The other scenarios cover the recovery of a
// damaged record, the refusals of the configuration, the reserved keys and the payload bounds, and the filled store.
namespace KeyValueStoreScenario {


inline int failureCount = 0;
inline int reportedCount = 0;


inline void Check(bool condition, const char* expression, const char* file, int line) {
	if (!condition) {
		failureCount++;

		if (reportedCount < 40) {
			reportedCount++;
			std::fprintf(stderr, "%s:%d: %s\n", file, line, expression);
		}
	}
}


inline void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, const char* file, int line) {
	if (actual != expected) {
		failureCount++;

		if (reportedCount < 40) {
			reportedCount++;
			std::fprintf(stderr, "%s:%d: %s is %d, expected %d\n", file, line, expression, static_cast<int>(actual),
				static_cast<int>(expected));
		}
	}
}


constexpr uint32 UnitBytes = 256;
constexpr uint32 ProgramBytes = 64;
constexpr uint32 KeyCount = 6;
constexpr uint32 SequenceLength = 60;
constexpr uint32 MaxPayloadBytes = 24;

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


inline Op MakeOp(uint32 index) {
	Op op;
	op.index = index;
	op.key = static_cast<uint16>(1 + (index * 5) % KeyCount);
	op.remove = (index % 11) == 7;
	op.length = 1 + (index * 7) % 20;
	return op;
}


// The payload of a write. Every byte is nonzero, and the bytes differ from the value of an earlier write of the same key.
inline Value PayloadOf(const Op& op) {
	Value bytes(op.length);
	for (uint32 index = 0; index < op.length; index++) {
		bytes[index] = static_cast<uint8>((op.index * 37 + index * 11) | 1);
	}

	return bytes;
}


inline Value Bytes(const char* text) {
	Value bytes;
	for (const char* position = text; *position != '\0'; position++) {
		bytes.push_back(static_cast<uint8>(*position));
	}

	return bytes;
}


template<typename StoreType>
ResultStatus ApplyOp(StoreType& store, const Op& op) {
	typename StoreType::KeyType key = static_cast<typename StoreType::KeyType>(op.key);
	if (op.remove) {
		return store.Remove(key);
	}

	Value payload = PayloadOf(op);
	return store.Write(key, std::span<const uint8>(payload));
}


// Reads key into value. An absent key gives an empty value. Returns false when the read fails for any other reason.
template<typename StoreType>
bool ReadKey(StoreType& store, uint16 key, Value& value) {
	std::array<uint8, MaxPayloadBytes> buffer{};
	uint32 length = 0;
	ResultStatus status = store.Read(static_cast<typename StoreType::KeyType>(key), std::span<uint8>(buffer), length);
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


// Checks that the store holds the reference exactly, after a fresh Init on the part.
template<typename StoreType>
bool VerifyExact(PowerCutFlash& flash, const Reference& reference) {
	StoreType store;
	bool passed = store.Init(flash) == ResultStatus::ok;
	KEY_VALUE_STORE_CHECK(passed);
	KEY_VALUE_STORE_CHECK(flash.refusals == 0);
	passed = passed && flash.refusals == 0;

	for (uint16 key = 1; key <= KeyCount; key++) {
		Value observed;
		if (!ReadKey(store, key, observed) || observed != reference[key]) {
			passed = false;
			KEY_VALUE_STORE_CHECK(observed == reference[key]);
		}
	}

	return passed;
}


// After a cut and a reboot: each key reads its old value, and the key of the operation that was cut may read its new value too.
// Then the store takes one more write and remove, so a store that the cut left unusable fails here.
template<typename StoreType>
bool VerifyAfterCut(PowerCutFlash& flash, const Reference& before, const Reference& after, uint16 changedKey) {
	flash.Reboot();

	KEY_VALUE_STORE_CHECK(flash.refusals == 0);
	bool passed = flash.refusals == 0;

	StoreType store;
	if (store.Init(flash) != ResultStatus::ok) {
		KEY_VALUE_STORE_CHECK(false);
		return false;
	}

	for (uint16 key = 1; key <= KeyCount; key++) {
		Value observed;
		if (!ReadKey(store, key, observed)) {
			passed = false;
			KEY_VALUE_STORE_CHECK(false);
			continue;
		}

		bool oldValue = observed == before[key];
		bool newValue = key == changedKey && observed == after[key];
		if (!oldValue && !newValue) {
			passed = false;
			KEY_VALUE_STORE_CHECK(oldValue || newValue);
		}
	}

	Value probe = Bytes("ok");
	if (store.Write(1, std::span<const uint8>(probe)) != ResultStatus::ok) {
		passed = false;
		KEY_VALUE_STORE_CHECK(false);
	}

	Value readBack;
	if (!ReadKey(store, 1, readBack) || readBack != probe) {
		passed = false;
		KEY_VALUE_STORE_CHECK(readBack == probe);
	}

	if (store.Remove(1) != ResultStatus::ok) {
		passed = false;
		KEY_VALUE_STORE_CHECK(false);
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
template<typename StoreType>
bool Simulate(PowerCutFlash& flash, CutRecord& record) {
	StoreType store;
	ResultStatus status = store.Init(flash);

	if (flash.IsDead()) {
		record = CutRecord();
		return true;
	}

	KEY_VALUE_STORE_STATUS(status, ResultStatus::ok);

	Reference reference{};
	for (uint32 index = 0; index < SequenceLength; index++) {
		Op op = MakeOp(index);
		Reference after = reference;
		after[op.key] = op.remove ? Value() : PayloadOf(op);

		ResultStatus result = ApplyOp(store, op);

		if (flash.IsDead()) {
			record.before = reference;
			record.after = after;
			record.key = op.key;
			return true;
		}

		KEY_VALUE_STORE_STATUS(result, ResultStatus::ok);
		reference = after;
	}

	record = CutRecord();
	record.before = reference;
	return false;
}


// Runs the sequence on a fresh part. With armed, the power is cut at cutPoint. A run that finishes gives the number of bytes the part
// programmed and erased, and the number of erases, and then its store is checked exactly against the reference.
template<typename StoreType>
bool RunCase(const Config& config, bool armed, uint64 cutPoint, uint64& bytes, uint32& erases) {
	PowerCutFlash flash(config.units, UnitBytes, config.writeUnit, ProgramBytes, config.rule, 12345U + static_cast<uint32>(cutPoint));
	if (armed) {
		flash.CutAt(cutPoint);
	}

	CutRecord record;
	if (Simulate<StoreType>(flash, record)) {
		return VerifyAfterCut<StoreType>(flash, record.before, record.after, record.key);
	}

	bytes = flash.BytesDone();
	erases = flash.erases;
	return VerifyExact<StoreType>(flash, record.before);
}


// The power is cut in the sequence, and then again in the recovery at Init, at every byte the recovery programs. The recovery must
// still leave each key old or new. The cut points of the sequence are taken every stride bytes, to keep the run short.
template<typename StoreType>
bool SweepRecovery(const Config& config, uint64 stride) {
	uint64 total = 0;
	uint32 erases = 0;
	if (!RunCase<StoreType>(config, false, 0, total, erases)) {
		return false;
	}

	bool passed = true;

	for (uint64 point = 0; point < total; point += stride) {
		PowerCutFlash outer(config.units, UnitBytes, config.writeUnit, ProgramBytes, config.rule, 777U + static_cast<uint32>(point));
		outer.CutAt(point);

		CutRecord record;
		if (!Simulate<StoreType>(outer, record)) {
			continue;
		}

		// The bytes that the recovery programs: a dry run of Init on a copy of the cut part.
		PowerCutFlash dry = outer;
		dry.Reboot();
		StoreType probe;
		KEY_VALUE_STORE_STATUS(probe.Init(dry), ResultStatus::ok);
		uint64 recoveryBytes = dry.BytesDone() - outer.BytesDone();

		for (uint64 inner = 0; inner < recoveryBytes; inner++) {
			PowerCutFlash again = outer;
			again.Reboot();
			again.CutAt(outer.BytesDone() + inner);

			StoreType recovering;
			ResultStatus status = recovering.Init(again);
			(void)status;

			if (!VerifyAfterCut<StoreType>(again, record.before, record.after, record.key)) {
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
template<typename StoreType>
void TestRecoveryInterrupted() {
	Config narrow{};
	narrow.rule = RewriteRule::clearBits;
	narrow.writeUnit = 1;
	narrow.units = 2;
	KEY_VALUE_STORE_CHECK(SweepRecovery<StoreType>(narrow, 24));

	Config padded{};
	padded.rule = RewriteRule::once;
	padded.writeUnit = 8;
	padded.units = 3;
	KEY_VALUE_STORE_CHECK(SweepRecovery<StoreType>(padded, 24));

	Config sixteen{};
	sixteen.rule = RewriteRule::once;
	sixteen.writeUnit = 16;
	sixteen.units = 2;
	KEY_VALUE_STORE_CHECK(SweepRecovery<StoreType>(sixteen, 24));
}


// Sweeps the power cut over every byte of the sequence of one configuration. The sequence without a cut must compact, so the erase
// units are all used.
template<typename StoreType>
bool SweepConfig(const Config& config) {
	uint64 total = 0;
	uint32 erases = 0;
	bool passed = RunCase<StoreType>(config, false, 0, total, erases);

	KEY_VALUE_STORE_CHECK(erases >= 4);

	for (uint64 point = 0; point < total; point++) {
		uint64 unusedBytes = 0;
		uint32 unusedErases = 0;

		if (!RunCase<StoreType>(config, true, point, unusedBytes, unusedErases)) {
			passed = false;
			std::fprintf(stderr, "  cut at byte %lu of %lu, rule %d, write unit %lu, units %lu\n",
				static_cast<unsigned long>(point), static_cast<unsigned long>(total), static_cast<int>(config.rule),
				static_cast<unsigned long>(config.writeUnit), static_cast<unsigned long>(config.units));
		}
	}

	return passed;
}


// Every power-cut point, on both rewrite rules, the three write units and two or three erase units.
template<typename StoreType>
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
				SweepConfig<StoreType>(config);
			}
		}
	}
}


// A record whose marker is corrupted ends the scan of its unit. The records before it stay, and the one after it is not visible. The
// next write compacts first, so the store is usable.
template<typename StoreType>
void TestBrokenHeaderMidUnit() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 7U);

	{
		StoreType store;
		KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(1, Bytes("AAAA")), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(2, Bytes("BBBB")), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(1, Bytes("CCCC")), ResultStatus::ok);
	}

	// The third record starts at 40 (a header of 8, a copy-complete record of 8, and two records of 12 bytes). Its marker is at 46.
	flash.Poke(40 + 6, 0x00);
	flash.Reboot();

	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	Value value;
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value == Bytes("AAAA"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 2, value) && value == Bytes("BBBB"));

	KEY_VALUE_STORE_STATUS(store.Write(3, Bytes("DDDD")), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadKey(store, 3, value) && value == Bytes("DDDD"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value == Bytes("AAAA"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 2, value) && value == Bytes("BBBB"));
	KEY_VALUE_STORE_CHECK(flash.erases >= 2);
}


// A record whose CRC fails is skipped: the record before it is the latest valid value of its key, and the store goes on after it.
template<typename StoreType>
void TestDamagedRecordSkipped() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 9U);

	{
		StoreType store;
		KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(1, Bytes("AAAA")), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(2, Bytes("BBBB")), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(1, Bytes("CCCC")), ResultStatus::ok);
	}

	// The payload of the third record is at 48, after its header at 40.
	flash.Poke(40 + 8, 0x00);
	flash.Reboot();

	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	Value value;
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value == Bytes("AAAA"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 2, value) && value == Bytes("BBBB"));

	KEY_VALUE_STORE_STATUS(store.Write(3, Bytes("DD")), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadKey(store, 3, value) && value == Bytes("DD"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value == Bytes("AAAA"));
}


// A payload bound of MaxPayload fits when the header, the copy-complete record and one such record fill an erase unit exactly.
// One byte more does not fit, and Init refuses it.
template<template<uint32 MaxPayload> class StoreOf>
void TestRecordDoesNotFit() {
	PowerCutFlash fitting(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 3U);
	StoreOf<232> fits;
	KEY_VALUE_STORE_STATUS(fits.Init(fitting), ResultStatus::ok);

	PowerCutFlash tooBig(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 3U);
	StoreOf<233> notFits;
	KEY_VALUE_STORE_STATUS(notFits.Init(tooBig), ResultStatus::invalidParameter);

	// With a write unit of 16 the record is padded to 16, so 216 bytes fit and 217 do not.
	PowerCutFlash paddedFits(2, UnitBytes, 16, ProgramBytes, RewriteRule::once, 3U);
	StoreOf<216> paddedOk;
	KEY_VALUE_STORE_STATUS(paddedOk.Init(paddedFits), ResultStatus::ok);

	PowerCutFlash paddedTooBig(2, UnitBytes, 16, ProgramBytes, RewriteRule::once, 3U);
	StoreOf<217> paddedNotOk;
	KEY_VALUE_STORE_STATUS(paddedNotOk.Init(paddedTooBig), ResultStatus::invalidParameter);
}


inline RawFlashGeometry ValidGeometry() {
	RawFlashGeometry geometry;
	geometry.capacity = 512;
	geometry.addressUnit = 1;
	geometry.programSize = 64;
	geometry.eraseSize = 256;
	geometry.writeUnit = 1;
	geometry.rewrite = RewriteRule::clearBits;
	return geometry;
}


// The configuration the store refuses: an empty part, a single unit, a capacity that is not whole units, an address unit that is not a
// byte, a missing program or erase unit, and write units that are not a power of two up to 16, or that do not divide the units.
template<typename StoreType>
void TestConfigurationRefused() {
	PowerCutFlash empty(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	RawFlashGeometry zero = ValidGeometry();
	zero.capacity = 0;
	empty.OverrideGeometry(zero);
	StoreType emptyStore;
	KEY_VALUE_STORE_STATUS(emptyStore.Init(empty), ResultStatus::noInit);

	RawFlashGeometry single = ValidGeometry();
	single.capacity = 256;
	PowerCutFlash oneUnit(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	oneUnit.OverrideGeometry(single);
	StoreType singleStore;
	KEY_VALUE_STORE_STATUS(singleStore.Init(oneUnit), ResultStatus::invalidParameter);

	RawFlashGeometry partial = ValidGeometry();
	partial.capacity = 600;
	PowerCutFlash notWhole(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	notWhole.OverrideGeometry(partial);
	StoreType partialStore;
	KEY_VALUE_STORE_STATUS(partialStore.Init(notWhole), ResultStatus::invalidParameter);

	RawFlashGeometry nibble = ValidGeometry();
	nibble.addressUnit = 4;
	PowerCutFlash addressed(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	addressed.OverrideGeometry(nibble);
	StoreType addressedStore;
	KEY_VALUE_STORE_STATUS(addressedStore.Init(addressed), ResultStatus::invalidParameter);

	RawFlashGeometry noProgram = ValidGeometry();
	noProgram.programSize = 0;
	PowerCutFlash unprogrammed(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
	unprogrammed.OverrideGeometry(noProgram);
	StoreType unprogrammedStore;
	KEY_VALUE_STORE_STATUS(unprogrammedStore.Init(unprogrammed), ResultStatus::invalidParameter);

	const uint32 badWriteUnits[] = {0, 3, 32};
	for (uint32 writeUnit : badWriteUnits) {
		RawFlashGeometry geometry = ValidGeometry();
		geometry.writeUnit = writeUnit;
		PowerCutFlash part(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 1U);
		part.OverrideGeometry(geometry);
		StoreType store;
		KEY_VALUE_STORE_STATUS(store.Init(part), ResultStatus::invalidParameter);
	}

	RawFlashGeometry misaligned = ValidGeometry();
	misaligned.writeUnit = 16;
	misaligned.programSize = 24;
	PowerCutFlash programMismatch(2, UnitBytes, 16, ProgramBytes, RewriteRule::once, 1U);
	programMismatch.OverrideGeometry(misaligned);
	StoreType mismatchStore;
	KEY_VALUE_STORE_STATUS(mismatchStore.Init(programMismatch), ResultStatus::invalidParameter);
}


// The reserved keys are refused by every call that names a key, and the first key below them is an ordinary key.
template<typename StoreType>
void TestReservedKeysRefused() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 5U);
	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	const uint16 reserved[] = {0xFFF0, 0xFFF1, 0xFFFF};
	Value payload = Bytes("x");
	for (uint16 key : reserved) {
		KEY_VALUE_STORE_STATUS(store.Write(key, std::span<const uint8>(payload)), ResultStatus::invalidParameter);
		KEY_VALUE_STORE_STATUS(store.Remove(key), ResultStatus::invalidParameter);

		std::array<uint8, MaxPayloadBytes> buffer{};
		uint32 length = 0;
		KEY_VALUE_STORE_STATUS(store.Read(key, std::span<uint8>(buffer), length), ResultStatus::invalidParameter);
	}

	KEY_VALUE_STORE_STATUS(store.Write(0xFFEF, std::span<const uint8>(payload)), ResultStatus::ok);
}


// A payload holds 1 to MaxPayload bytes. An empty payload is refused, as is one byte more than the bound.
template<typename StoreType>
void TestPayloadBounds() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 5U);
	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	Value empty;
	KEY_VALUE_STORE_STATUS(store.Write(1, std::span<const uint8>(empty)), ResultStatus::invalidParameter);

	Value tooLong(MaxPayloadBytes + 1, 0x42);
	KEY_VALUE_STORE_STATUS(store.Write(1, std::span<const uint8>(tooLong)), ResultStatus::invalidParameter);

	Value largest(MaxPayloadBytes, 0x42);
	KEY_VALUE_STORE_STATUS(store.Write(1, std::span<const uint8>(largest)), ResultStatus::ok);

	std::array<uint8, MaxPayloadBytes + 1> buffer{};
	uint32 length = 0;
	KEY_VALUE_STORE_STATUS(store.Read(1, std::span<uint8>(buffer), length), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(length == MaxPayloadBytes);
}


// Every call before Init is noInit, so a store that was never attached cannot write.
template<typename StoreType>
void TestNoInitBeforeInit() {
	StoreType store;
	Value payload = Bytes("x");
	std::array<uint8, MaxPayloadBytes> buffer{};
	uint32 length = 0;

	KEY_VALUE_STORE_STATUS(store.Write(1, std::span<const uint8>(payload)), ResultStatus::noInit);
	KEY_VALUE_STORE_STATUS(store.Read(1, std::span<uint8>(buffer), length), ResultStatus::noInit);
	KEY_VALUE_STORE_STATUS(store.Remove(1), ResultStatus::noInit);
	auto ignore = [](uint16 key, std::span<const uint8> value) {
		(void)key;
		(void)value;
	};
	ResultStatus forEachStatus = store.ForEach(ignore);
	KEY_VALUE_STORE_STATUS(forEachStatus, ResultStatus::noInit);
	KEY_VALUE_STORE_STATUS(store.Format(), ResultStatus::noInit);
}


// With eight 28-byte records in a unit of 256 bytes, a ninth key does not fit even after a compaction: the write is filled, and the
// keys already stored stay. Removing one key makes room for the new one.
template<typename StoreType>
void TestFilledStore() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 11U);
	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	Value payload(20, 0x33);
	for (uint16 key = 1; key <= 8; key++) {
		payload[0] = static_cast<uint8>(key);
		KEY_VALUE_STORE_STATUS(store.Write(key, std::span<const uint8>(payload)), ResultStatus::ok);
	}

	KEY_VALUE_STORE_STATUS(store.Write(9, std::span<const uint8>(payload)), ResultStatus::filled);

	Value value;
	for (uint16 key = 1; key <= 8; key++) {
		KEY_VALUE_STORE_CHECK(ReadKey(store, key, value) && value.size() == 20 && value[0] == key);
	}

	KEY_VALUE_STORE_CHECK(ReadKey(store, 9, value) && value.empty());

	KEY_VALUE_STORE_STATUS(store.Remove(1), ResultStatus::ok);
	KEY_VALUE_STORE_STATUS(store.Write(9, std::span<const uint8>(payload)), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadKey(store, 9, value) && value.size() == 20);
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value.empty());
	KEY_VALUE_STORE_CHECK(ReadKey(store, 8, value) && value.size() == 20 && value[0] == 8);
}


// ForEach calls back once for each live key with its latest value, and the removed key is not called back. Format then empties the
// store, and the empty store survives a reboot.
template<typename StoreType>
void TestForEachAndFormat() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 13U);
	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	Value first = Bytes("A1");
	Value second = Bytes("B1");
	Value third = Bytes("C1");
	Value secondAgain = Bytes("B2");
	KEY_VALUE_STORE_STATUS(store.Write(1, std::span<const uint8>(first)), ResultStatus::ok);
	KEY_VALUE_STORE_STATUS(store.Write(2, std::span<const uint8>(second)), ResultStatus::ok);
	KEY_VALUE_STORE_STATUS(store.Write(3, std::span<const uint8>(third)), ResultStatus::ok);
	KEY_VALUE_STORE_STATUS(store.Write(2, std::span<const uint8>(secondAgain)), ResultStatus::ok);
	KEY_VALUE_STORE_STATUS(store.Remove(3), ResultStatus::ok);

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
	ResultStatus collectStatus = store.ForEach(collect);
	KEY_VALUE_STORE_STATUS(collectStatus, ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(visits == 2);
	KEY_VALUE_STORE_CHECK(sawFirst);
	KEY_VALUE_STORE_CHECK(sawSecond);

	KEY_VALUE_STORE_STATUS(store.Format(), ResultStatus::ok);

	Value value;
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value.empty());
	KEY_VALUE_STORE_CHECK(ReadKey(store, 2, value) && value.empty());

	flash.Reboot();
	StoreType reopened;
	KEY_VALUE_STORE_STATUS(reopened.Init(flash), ResultStatus::ok);
	uint32 remaining = 0;
	auto count = [&](uint16 key, std::span<const uint8> payload) {
		(void)key;
		(void)payload;
		remaining++;
	};
	ResultStatus countStatus = reopened.ForEach(count);
	KEY_VALUE_STORE_STATUS(countStatus, ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(remaining == 0);
}


// Runs every single-record scenario on the store type StoreOf, with the payload bound MaxPayloadBytes.
template<template<uint32 MaxPayload> class StoreOf>
void RunSingleRecordScenarios() {
	using StoreType = StoreOf<MaxPayloadBytes>;

	TestPowerCutSweep<StoreType>();
	TestRecoveryInterrupted<StoreType>();
	TestBrokenHeaderMidUnit<StoreType>();
	TestDamagedRecordSkipped<StoreType>();
	TestRecordDoesNotFit<StoreOf>();
	TestConfigurationRefused<StoreType>();
	TestReservedKeysRefused<StoreType>();
	TestPayloadBounds<StoreType>();
	TestNoInitBeforeInit<StoreType>();
	TestFilledStore<StoreType>();
	TestForEachAndFormat<StoreType>();
}


} // namespace KeyValueStoreScenario
