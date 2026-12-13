#include <Utilities/Database/KeyValueStore/KeyValueStore.h>
#include "KeyValueStoreScenarios.h"
#include <array>
#include <cstddef>
#include <cstdio>
#include <vector>


// Host tests of KeyValueStore over the power-cut model. The single-record scenarios of KeyValueStoreScenarios.h run on it, and the group
// scenarios below cut the power inside a group write at every byte. A group is all or nothing after a reboot, on both rewrite rules and
// the three write units.

using namespace KeyValueStoreScenario;

using Store = KeyValueStore<MaxPayloadBytes>;


namespace {


// The payloads of a group. Record i takes key + i, and the bytes of each record differ from the bytes of the others.
struct GroupSource {
	uint16 key = 1;
	std::vector<Value> values;


	Store::GroupItem operator()(uint32 index) const {
		Store::GroupItem item;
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
bool Prefill(Store& store, uint32 count, Reference& reference) {
	reference = Reference{};
	for (uint32 index = 0; index < count; index++) {
		Value value(8, static_cast<uint8>(0x30 + index));
		if (store.Write(1, std::span<const uint8>(value)) != ResultStatus::ok) {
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


// After a reboot, every key of the store reads the whole old state or the whole new state, and the store takes a write.
bool VerifyWholeState(PowerCutFlash& flash, const Reference& before, const Reference& after) {
	flash.Reboot();

	Store store;
	if (store.Init(flash) != ResultStatus::ok) {
		KEY_VALUE_STORE_CHECK(false);
		return false;
	}

	bool allOld = true;
	bool allNew = true;
	for (uint16 key = 1; key <= KeyCount; key++) {
		Value observed;
		if (!ReadKey(store, key, observed)) {
			KEY_VALUE_STORE_CHECK(false);
			return false;
		}

		allOld = allOld && observed == before[key];
		allNew = allNew && observed == after[key];
	}

	KEY_VALUE_STORE_CHECK(allOld || allNew);

	Value probe = Bytes("ok");
	KEY_VALUE_STORE_STATUS(store.Write(1, std::span<const uint8>(probe)), ResultStatus::ok);

	Value readBack;
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, readBack) && readBack == probe);
	KEY_VALUE_STORE_CHECK(flash.refusals == 0);
	return allOld || allNew;
}


struct GroupRun {
	uint64 bytes = 0;
	uint32 erases = 0;
	bool cut = false;
	ResultStatus status = ResultStatus::ok;
};


// Prefills the store, then writes a group of count records of length bytes. With armed, the power is cut cut bytes into the group write.
// The states before and after the group are set, so a caller can check the state after a cut.
GroupRun RunGroup(PowerCutFlash& flash, uint32 prefill, uint32 count, uint32 length, bool armed, uint64 cut, Reference& before,
	Reference& after) {
	Store store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(Prefill(store, prefill, before));

	GroupSource source = MakeGroup(count, length);
	after = GroupAfter(before, source, count);

	uint64 start = flash.BytesDone();
	uint32 erasesBefore = flash.erases;
	if (armed) {
		flash.CutAt(start + cut);
	}

	GroupRun run;
	run.status = store.WriteGroup(count, source);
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
	KEY_VALUE_STORE_STATUS(full.status, ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(!full.cut);
	KEY_VALUE_STORE_CHECK((full.erases > 0) == expectErase);

	bool passed = full.status == ResultStatus::ok && VerifyExact<Store>(measured, after);

	for (uint64 cut = 0; cut < full.bytes; cut++) {
		PowerCutFlash flash = MakeFlash(config);
		Reference cutBefore{};
		Reference cutAfter{};
		GroupRun run = RunGroup(flash, prefill, count, length, true, cut, cutBefore, cutAfter);
		KEY_VALUE_STORE_CHECK(run.cut);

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

			KEY_VALUE_STORE_CHECK(SweepGroup(config, 1, 1, 5, false));
			KEY_VALUE_STORE_CHECK(SweepGroup(config, 1, 2, 5, false));
			KEY_VALUE_STORE_CHECK(SweepGroup(config, 1, 3, 5, false));
			KEY_VALUE_STORE_CHECK(SweepGroup(config, 1, 5, MaxPayloadBytes, false));
			KEY_VALUE_STORE_CHECK(SweepGroup(config, 14, KeyCount, MaxPayloadBytes, true));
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
			Store singleStore;
			Store groupStore;
			KEY_VALUE_STORE_STATUS(singleStore.Init(single), ResultStatus::ok);
			KEY_VALUE_STORE_STATUS(groupStore.Init(grouped), ResultStatus::ok);

			for (uint32 index = 0; index < SequenceLength; index++) {
				Op op = MakeOp(index);
				if (op.remove) {
					continue;
				}

				Value payload = PayloadOf(op);
				KEY_VALUE_STORE_STATUS(singleStore.Write(op.key, std::span<const uint8>(payload)), ResultStatus::ok);

				GroupSource one;
				one.key = op.key;
				one.values.push_back(payload);
				KEY_VALUE_STORE_STATUS(groupStore.WriteGroup(1, one), ResultStatus::ok);
			}

			KEY_VALUE_STORE_CHECK(single.erases > 0);
			KEY_VALUE_STORE_CHECK(single.erases == grouped.erases);
			for (uint32 address = 0; address < config.units * UnitBytes; address++) {
				KEY_VALUE_STORE_CHECK(single.Peek(address) == grouped.Peek(address));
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
	Store fits;
	KEY_VALUE_STORE_STATUS(fits.Init(fitting), ResultStatus::ok);
	KEY_VALUE_STORE_STATUS(fits.WriteGroup(7, MakeGroup(7, MaxPayloadBytes)), ResultStatus::ok);

	Value value;
	KEY_VALUE_STORE_CHECK(ReadKey(fits, 7, value) && value.size() == MaxPayloadBytes);

	PowerCutFlash refused = MakeFlash(config);
	Store tight;
	KEY_VALUE_STORE_STATUS(tight.Init(refused), ResultStatus::ok);
	KEY_VALUE_STORE_STATUS(tight.Write(1, Bytes("AAAA")), ResultStatus::ok);

	uint64 before = refused.BytesDone();
	uint32 erasesBefore = refused.erases;
	KEY_VALUE_STORE_STATUS(tight.WriteGroup(8, MakeGroup(8, MaxPayloadBytes)), ResultStatus::filled);
	KEY_VALUE_STORE_CHECK(refused.BytesDone() == before);
	KEY_VALUE_STORE_CHECK(refused.erases == erasesBefore);
	KEY_VALUE_STORE_CHECK(ReadKey(tight, 1, value) && value == Bytes("AAAA"));
	KEY_VALUE_STORE_CHECK(ReadKey(tight, 2, value) && value.empty());
}


// A group is refused with invalidParameter when it has no records, when a key is reserved, and when a payload is empty or longer than
// MaxPayload. A refused group writes nothing.
void TestGroupRefusals() {
	Config config{};
	config.rule = RewriteRule::clearBits;
	config.writeUnit = 1;
	config.units = 2;

	PowerCutFlash flash = MakeFlash(config);
	Store store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);
	uint64 start = flash.BytesDone();
	uint32 erasesBefore = flash.erases;

	Value payload = Bytes("xy");
	Value longValue(MaxPayloadBytes + 1, 0x42);

	auto none = [](uint32 index) -> Store::GroupItem {
		(void)index;
		return Store::GroupItem();
	};
	KEY_VALUE_STORE_STATUS(store.WriteGroup(0, none), ResultStatus::invalidParameter);

	auto reserved = [&payload](uint32 index) -> Store::GroupItem {
		Store::GroupItem item;
		item.key = index == 0 ? static_cast<uint16>(1) : static_cast<uint16>(0xFFF0);
		item.payload = std::span<const uint8>(payload);
		return item;
	};
	KEY_VALUE_STORE_STATUS(store.WriteGroup(2, reserved), ResultStatus::invalidParameter);

	auto empty = [](uint32 index) -> Store::GroupItem {
		Store::GroupItem item;
		item.key = static_cast<uint16>(1 + index);
		return item;
	};
	KEY_VALUE_STORE_STATUS(store.WriteGroup(2, empty), ResultStatus::invalidParameter);

	auto tooLong = [&longValue](uint32 index) -> Store::GroupItem {
		Store::GroupItem item;
		item.key = static_cast<uint16>(1 + index);
		item.payload = std::span<const uint8>(longValue);
		return item;
	};
	KEY_VALUE_STORE_STATUS(store.WriteGroup(2, tooLong), ResultStatus::invalidParameter);

	KEY_VALUE_STORE_CHECK(flash.BytesDone() == start);
	KEY_VALUE_STORE_CHECK(flash.erases == erasesBefore);
}


// A group with a damaged middle record is dropped whole, with the records after it. The keys keep their values from before the group,
// and the store goes on taking writes.
void TestDamagedGroupDropped() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 9U);

	{
		Store store;
		KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(1, Bytes("AAAA")), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(2, Bytes("BBBB")), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(3, Bytes("CCCC")), ResultStatus::ok);

		GroupSource group;
		group.values.push_back(Bytes("XXXX"));
		group.values.push_back(Bytes("YYYY"));
		group.values.push_back(Bytes("ZZZZ"));
		KEY_VALUE_STORE_STATUS(store.WriteGroup(3, group), ResultStatus::ok);
	}

	// The records of the group start at 52, 64 and 76, and the payload of the middle one is at 72.
	flash.Poke(72, 0x00);
	flash.Reboot();

	Store store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	Value value;
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value == Bytes("AAAA"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 2, value) && value == Bytes("BBBB"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 3, value) && value == Bytes("CCCC"));

	KEY_VALUE_STORE_STATUS(store.Write(4, Bytes("DD")), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadKey(store, 4, value) && value == Bytes("DD"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value == Bytes("AAAA"));
}


// A group whose second record is refused by the part fails midway. The group is never seen: the next Write compacts, and after a
// reboot the keys hold their values from before the group and the write.
void TestFailedGroupNeverSeen() {
	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 15U);

	{
		Store store;
		KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(1, Bytes("AAAA")), ResultStatus::ok);
		KEY_VALUE_STORE_STATUS(store.Write(2, Bytes("BBBB")), ResultStatus::ok);

		// The records of the group start at 40 and 52. A zero byte in the second header makes the part refuse its program.
		flash.Poke(52, 0x00);

		GroupSource group;
		group.values.push_back(Bytes("XXXX"));
		group.values.push_back(Bytes("YYYY"));
		group.values.push_back(Bytes("ZZZZ"));
		KEY_VALUE_STORE_STATUS(store.WriteGroup(3, group), ResultStatus::writeError);
		KEY_VALUE_STORE_STATUS(store.Write(4, Bytes("DDDD")), ResultStatus::ok);
	}

	flash.Reboot();

	Store store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	Value value;
	KEY_VALUE_STORE_CHECK(ReadKey(store, 1, value) && value == Bytes("AAAA"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 2, value) && value == Bytes("BBBB"));
	KEY_VALUE_STORE_CHECK(ReadKey(store, 3, value) && value.empty());
	KEY_VALUE_STORE_CHECK(ReadKey(store, 4, value) && value == Bytes("DDDD"));
}


// The layout helpers that FlashEeprom sizes its groups by: the padded record size, and the room of an erase unit after its header and
// its copy-complete record.
void TestLayoutHelpers() {
	KEY_VALUE_STORE_CHECK(Store::RecordBytes(20, 8) == 32);
	KEY_VALUE_STORE_CHECK(Store::RecordBytes(0, 1) == 8);
	KEY_VALUE_STORE_CHECK(Store::RecordBytes(4, 16) == 16);

	RawFlashGeometry geometry = ValidGeometry();
	KEY_VALUE_STORE_CHECK(Store::UnitRoom(geometry) == 240);

	geometry.writeUnit = 16;
	KEY_VALUE_STORE_CHECK(Store::UnitRoom(geometry) == 224);

	geometry.writeUnit = 0;
	KEY_VALUE_STORE_CHECK(Store::UnitRoom(geometry) == 0);
}


} // namespace


int main() {
	RunSingleRecordScenarios<KeyValueStore>();
	TestGroupPowerCutSweep();
	TestGroupOfOneIsWriteBytes();
	TestGroupFitBound();
	TestGroupRefusals();
	TestDamagedGroupDropped();
	TestFailedGroupNeverSeen();
	TestLayoutHelpers();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestKeyValueStore: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestKeyValueStore: all checks passed\n");
	return 0;
}
