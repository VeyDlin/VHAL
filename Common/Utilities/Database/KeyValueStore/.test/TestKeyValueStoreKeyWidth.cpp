#include <Utilities/Database/KeyValueStore/KeyValueStore.h>
#include "KeyValueStoreScenarios.h"
#include "LegacyImage.h"
#include "LegacySequence.h"
#include <array>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <vector>


// Host tests of the key width of KeyValueStore: uint8, uint16 (the default) and uint32. Each width runs the power-cut sweep of the
// single-record writes, removes and compactions, a power cut inside every group, and the reserved keys. A uint32 store holds keys above
// 65535. The default store reads an image written by the code before the key width parameter, and the same sequence writes the same bytes.

using namespace KeyValueStoreScenario;

namespace {


template<typename Key>
using Store = KeyValueStore<MaxPayloadBytes, Key>;


// The reserved keys of each width: the 16 largest values of the key type. The first of them is the copy-complete key.
static_assert(Store<uint8>::FirstReservedKey == 0xF0U, "uint8: the reserved keys are 0xF0 to 0xFF");
static_assert(Store<uint16>::FirstReservedKey == 0xFFF0U, "uint16: the reserved keys are 0xFFF0 to 0xFFFF, as before");
static_assert(Store<uint32>::FirstReservedKey == 0xFFFFFFF0U, "uint32: the reserved keys are 0xFFFFFFF0 to 0xFFFFFFFF");
static_assert(KeyValueStore<MaxPayloadBytes>::FirstReservedKey == KeyValueStore<MaxPayloadBytes, uint16>::FirstReservedKey,
	"the default key is uint16");


// Reads key of any width into value. An absent key gives an empty value. Returns false when the read fails for any other reason.
template<typename StoreType>
bool ReadAny(StoreType& store, typename StoreType::KeyType key, Value& value) {
	std::array<uint8, MaxPayloadBytes> buffer{};
	uint32 length = 0;
	ResultStatus status = store.Read(key, std::span<uint8>(buffer), length);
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


// Writes, reads, overwrites and removes one key, and reads an absent key as notFound, for one width.
template<typename StoreType>
void TestWidthWriteReadRemove() {
	using Key = typename StoreType::KeyType;

	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 21U);
	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	const Key key = static_cast<Key>(1);
	Value first = Bytes("abcd");
	Value value;
	KEY_VALUE_STORE_STATUS(store.Write(key, std::span<const uint8>(first)), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadAny(store, key, value) && value == first);

	Value second = Bytes("ef");
	KEY_VALUE_STORE_STATUS(store.Write(key, std::span<const uint8>(second)), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadAny(store, key, value) && value == second);

	KEY_VALUE_STORE_STATUS(store.Remove(key), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadAny(store, key, value) && value.empty());

	const Key absent = static_cast<Key>(2);
	std::array<uint8, MaxPayloadBytes> buffer{};
	uint32 length = 0;
	KEY_VALUE_STORE_STATUS(store.Read(absent, std::span<uint8>(buffer), length), ResultStatus::notFound);

	StoreType reopened;
	KEY_VALUE_STORE_STATUS(reopened.Init(flash), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadAny(reopened, key, value) && value.empty());
	KEY_VALUE_STORE_CHECK(ReadAny(reopened, static_cast<Key>(1), value) && value.empty());
	KEY_VALUE_STORE_CHECK(flash.refusals == 0);
}


// The group of one record, the atomic group of three, and the group's records read back, for one width.
template<typename StoreType>
void TestWidthGroupWrite() {
	using Key = typename StoreType::KeyType;

	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 23U);
	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	std::vector<Value> values = {Bytes("one"), Bytes("two-two"), Bytes("3")};
	auto source = [&values](uint32 index) -> typename StoreType::GroupItem {
		typename StoreType::GroupItem item;
		item.key = static_cast<Key>(2 + index);
		item.payload = std::span<const uint8>(values[index]);
		return item;
	};
	KEY_VALUE_STORE_STATUS(store.WriteGroup(3, source), ResultStatus::ok);

	Value value;
	for (uint32 index = 0; index < 3; index++) {
		KEY_VALUE_STORE_CHECK(ReadAny(store, static_cast<Key>(2 + index), value) && value == values[index]);
	}

	StoreType reopened;
	KEY_VALUE_STORE_STATUS(reopened.Init(flash), ResultStatus::ok);
	for (uint32 index = 0; index < 3; index++) {
		KEY_VALUE_STORE_CHECK(ReadAny(reopened, static_cast<Key>(2 + index), value) && value == values[index]);
	}

	KEY_VALUE_STORE_CHECK(flash.refusals == 0);
}


// Writes the value old under key 1, then runs one group of three records on keys 1 to 3, and cuts the power at cutOffset bytes into
// the group when armed. Returns false when the state after the reboot is neither all old nor all new, or when the part refused a
// program. groupBytes is the number of bytes the group programs when the power is not cut.
template<typename StoreType>
bool RunGroupCase(const Config& config, bool armed, uint64 cutOffset, uint64& groupBytes) {
	using Key = typename StoreType::KeyType;

	PowerCutFlash flash(config.units, UnitBytes, config.writeUnit, ProgramBytes, config.rule,
		61U + static_cast<uint32>(cutOffset));
	StoreType store;
	if (store.Init(flash) != ResultStatus::ok) {
		return false;
	}

	Value old = Bytes("old");
	if (store.Write(static_cast<Key>(1), std::span<const uint8>(old)) != ResultStatus::ok) {
		return false;
	}

	std::vector<Value> values = {Bytes("new1"), Bytes("new2-longer"), Bytes("n3")};
	auto source = [&values](uint32 index) -> typename StoreType::GroupItem {
		typename StoreType::GroupItem item;
		item.key = static_cast<Key>(1 + index);
		item.payload = std::span<const uint8>(values[index]);
		return item;
	};

	uint64 start = flash.BytesDone();
	if (armed) {
		flash.CutAt(start + cutOffset);
	}

	store.WriteGroup(3, source);
	groupBytes = flash.BytesDone() - start;

	flash.Reboot();
	StoreType reopened;
	if (reopened.Init(flash) != ResultStatus::ok) {
		return false;
	}

	Value first;
	Value second;
	Value third;
	bool read = ReadAny(reopened, static_cast<Key>(1), first) && ReadAny(reopened, static_cast<Key>(2), second) &&
		ReadAny(reopened, static_cast<Key>(3), third);
	if (!read) {
		return false;
	}

	bool allOld = first == old && second.empty() && third.empty();
	bool allNew = first == values[0] && second == values[1] && third == values[2];
	if (flash.refusals != 0) {
		return false;
	}

	return armed ? (allOld || allNew) : allNew;
}


// Sweeps the power cut over every byte of the group, on one configuration: after each cut and reboot, the group is all old or all new.
template<typename StoreType>
bool SweepWidthGroup(const Config& config) {
	uint64 total = 0;
	bool passed = RunGroupCase<StoreType>(config, false, 0, total);
	KEY_VALUE_STORE_CHECK(passed);
	KEY_VALUE_STORE_CHECK(total > 0);

	for (uint64 point = 0; point < total; point++) {
		uint64 unusedBytes = 0;
		if (!RunGroupCase<StoreType>(config, true, point, unusedBytes)) {
			passed = false;
			std::fprintf(stderr, "  group cut at byte %lu of %lu, rule %d, write unit %lu\n", static_cast<unsigned long>(point),
				static_cast<unsigned long>(total), static_cast<int>(config.rule), static_cast<unsigned long>(config.writeUnit));
		}
	}

	return passed;
}


// A power cut inside every group, on both rewrite rules and the three write units.
template<typename StoreType>
void TestWidthGroupPowerCut() {
	const uint32 writeUnits[] = {1, 8, 16};
	const RewriteRule rules[] = {RewriteRule::clearBits, RewriteRule::once};

	for (RewriteRule rule : rules) {
		for (uint32 writeUnit : writeUnits) {
			Config config{};
			config.rule = rule;
			config.writeUnit = writeUnit;
			config.units = 2;
			KEY_VALUE_STORE_CHECK(SweepWidthGroup<StoreType>(config));
		}
	}
}


// The reserved keys of the width are refused by every call that names them: the 16 largest values, from FirstReservedKey up. The key
// below them is an ordinary key, and it is stored and read back.
template<typename StoreType>
void TestWidthReservedKeys() {
	using Key = typename StoreType::KeyType;
	const Key maximum = std::numeric_limits<Key>::max();

	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 41U);
	StoreType store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);

	const Key refused[] = {static_cast<Key>(maximum - 15), static_cast<Key>(maximum - 14), maximum};
	Value payload = Bytes("x");
	for (Key key : refused) {
		KEY_VALUE_STORE_STATUS(store.Write(key, std::span<const uint8>(payload)), ResultStatus::invalidParameter);
		KEY_VALUE_STORE_STATUS(store.Remove(key), ResultStatus::invalidParameter);

		std::array<uint8, MaxPayloadBytes> buffer{};
		uint32 length = 0;
		KEY_VALUE_STORE_STATUS(store.Read(key, std::span<uint8>(buffer), length), ResultStatus::invalidParameter);
	}

	const Key ordinary = static_cast<Key>(maximum - 16);
	KEY_VALUE_STORE_STATUS(store.Write(ordinary, std::span<const uint8>(payload)), ResultStatus::ok);

	Value value;
	KEY_VALUE_STORE_CHECK(ReadAny(store, ordinary, value) && value == payload);
	KEY_VALUE_STORE_CHECK(flash.refusals == 0);
}


// A uint32 store holds keys above 65535. They are stored, survive a reboot and a compaction, and a remove works on them.
void TestWideKeys() {
	const uint32 keys[] = {65536U, 70000U, 0x7FFFFFFFU, 0xFFFFFFEFU};

	PowerCutFlash flash(2, UnitBytes, 1, ProgramBytes, RewriteRule::clearBits, 51U);
	{
		Store<uint32> store;
		KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);
		for (uint32 key : keys) {
			Value payload = Bytes("wide");
			KEY_VALUE_STORE_STATUS(store.Write(key, std::span<const uint8>(payload)), ResultStatus::ok);
		}
	}

	flash.Reboot();
	Store<uint32> reopened;
	KEY_VALUE_STORE_STATUS(reopened.Init(flash), ResultStatus::ok);
	Value value;
	for (uint32 key : keys) {
		KEY_VALUE_STORE_CHECK(ReadAny(reopened, key, value) && value == Bytes("wide"));
	}

	Value filler(12, 0x5A);
	for (uint32 index = 0; index < 40; index++) {
		KEY_VALUE_STORE_STATUS(reopened.Write(1, std::span<const uint8>(filler)), ResultStatus::ok);
	}

	KEY_VALUE_STORE_CHECK(flash.erases >= 3);
	KEY_VALUE_STORE_CHECK(ReadAny(reopened, 70000U, value) && value == Bytes("wide"));
	KEY_VALUE_STORE_CHECK(ReadAny(reopened, 0xFFFFFFEFU, value) && value == Bytes("wide"));

	KEY_VALUE_STORE_STATUS(reopened.Remove(70000U), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(ReadAny(reopened, 70000U, value) && value.empty());
	KEY_VALUE_STORE_CHECK(flash.refusals == 0);
}


// The sequence writes the bytes of the image of the code before the key width parameter, on a fresh part: the default store, with a
// uint16 key, is unchanged on the flash.
void TestSequenceWritesLegacyBytes() {
	PowerCutFlash flash(2, UnitBytes, 8, ProgramBytes, RewriteRule::once, 1U);
	KeyValueStore<MaxPayloadBytes> store;
	KEY_VALUE_STORE_STATUS(store.Init(flash), ResultStatus::ok);
	LegacySequence::Run(store);

	uint32 mismatches = 0;
	for (uint32 address = 0; address < LegacyImage::Bytes; address++) {
		if (flash.Peek(address) != LegacyImage::Part[address]) {
			mismatches++;
		}
	}

	KEY_VALUE_STORE_CHECK(mismatches == 0);
	KEY_VALUE_STORE_CHECK(flash.refusals == 0);
}


// The default store reads the image of the code before the key width parameter, and every key reads what the same sequence leaves.
void TestDefaultReadsLegacyImage() {
	PowerCutFlash image(2, UnitBytes, 8, ProgramBytes, RewriteRule::once, 1U);
	for (uint32 address = 0; address < LegacyImage::Bytes; address++) {
		image.Poke(address, LegacyImage::Part[address]);
	}

	KeyValueStore<MaxPayloadBytes> store;
	KEY_VALUE_STORE_STATUS(store.Init(image), ResultStatus::ok);
	KEY_VALUE_STORE_CHECK(image.refusals == 0);

	PowerCutFlash fresh(2, UnitBytes, 8, ProgramBytes, RewriteRule::once, 1U);
	KeyValueStore<MaxPayloadBytes> reference;
	KEY_VALUE_STORE_STATUS(reference.Init(fresh), ResultStatus::ok);
	LegacySequence::Run(reference);

	for (uint16 key = 1; key <= LegacySequence::KeyCount; key++) {
		Value observed;
		Value expected;
		KEY_VALUE_STORE_CHECK(ReadAny(store, key, observed));
		KEY_VALUE_STORE_CHECK(ReadAny(reference, key, expected));
		KEY_VALUE_STORE_CHECK(observed == expected);
	}

	KEY_VALUE_STORE_STATUS(store.Write(1, Bytes("ok")), ResultStatus::ok);
	Value value;
	KEY_VALUE_STORE_CHECK(ReadAny(store, 1, value) && value == Bytes("ok"));
}


// Every width runs the power-cut sweep of the single records, which covers the writes, the removes and the compactions, then the group
// sweep, the reserved keys and the basic operations. The default width's single-record sweep is TestKeyValueStore's, so it is not repeated.
template<typename StoreType>
void RunWidth() {
	if constexpr (!std::is_same_v<typename StoreType::KeyType, uint16>) {
		TestPowerCutSweep<StoreType>();
	}

	TestWidthWriteReadRemove<StoreType>();
	TestWidthGroupWrite<StoreType>();
	TestWidthGroupPowerCut<StoreType>();
	TestWidthReservedKeys<StoreType>();
}


} // namespace


int main() {
	RunWidth<Store<uint8>>();
	RunWidth<Store<uint16>>();
	RunWidth<Store<uint32>>();
	TestWideKeys();
	TestSequenceWritesLegacyBytes();
	TestDefaultReadsLegacyImage();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestKeyValueStoreKeyWidth: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestKeyValueStoreKeyWidth: all checks passed\n");
	return 0;
}
