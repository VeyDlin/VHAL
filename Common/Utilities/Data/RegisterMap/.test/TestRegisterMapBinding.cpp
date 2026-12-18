#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>


// The device form: the sources are declared inline. The expectations are written by hand from the rules of the merge, the checks and
// the batch, not from the code under test.


uint16 setpoint = 0;
uint32 rampMs = 500;
uint64 counter = 0;
std::array<uint16, 3> steps{ 1, 2, 3 };
uint16 holdValue = 1;


bool CheckSetpoint(uint16 value) {
	return value <= 1000;
}


int16 ReadTemperature() {
	return -2;
}


uint8 ReadState() {
	return 7;
}


uint16 ReadHold() {
	return holdValue;
}


int holdDepthAtSet = -1;


ResultStatus SetHold(uint16 value) {
	holdDepthAtSet = simCriticalDepth;
	if (value == 0xFFFF) {
		return ResultStatus::error;
	}
	holdValue = value;
	return ResultStatus::ok;
}


enum class Value : uint16 {
	setpoint = 0x0010,
	temperature = 0x0011,
	state = 0x0012,
	rampMs = 0x0020,
	counter = 0x0030,
	steps = 0x0040,
	hold = 0x0050
};


using Motor = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint>(Variable(&setpoint, &CheckSetpoint)).Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::temperature>(Computed(&ReadTemperature)).Modbus(RegisterTable::Input, 0x0011)
		.Entry<Value::state>(Computed(&ReadState))
		.Entry<Value::rampMs>(Variable(&rampMs)).Range(100, 60000).Modbus(RegisterTable::Holding, 0x0020)
		.Entry<Value::counter>(Variable(&counter)).Atomic()
		.Entry<Value::steps>(Variable(&steps))
		.Entry<Value::hold>(Computed(&ReadHold, &SetHold));
}>;


static_assert(BoundRegisterMap<Motor>);
static_assert(DescribedRegisterMap<Motor>);
static_assert(Motor::count == 7);
static_assert(std::is_same_v<Motor::TypeOf<Value::steps>, std::array<uint16, 3>>);

// The device form's description is its entries with the sources removed, so a PC that takes the description names no device symbol.
// The steps stay: the range and the placement of the description are the device's.
static_assert(std::is_same_v<Motor::Description::template EntryOf<Value::setpoint>::Source, RegisterMapNoSource>);
static_assert(std::is_same_v<Motor::Description::template EntryOf<Value::hold>::Source, RegisterMapNoSource>);
static_assert(Motor::Description::template EntryOf<Value::rampMs>::RangeStep::hasRange);
static_assert(Motor::Description::template EntryOf<Value::setpoint>::ModbusStep::hasModbus);


enum class Reading : uint16 {
	level = 0x0060
};


uint16 gaugeLevel = 3;


using Gauge = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Reading::level>(Variable(&gaugeLevel)).ReadOnly().Modbus(RegisterTable::Holding, 0x0060);
}>;


// The I2C placement of a device entry is its own, so the merge keeps it with the source the entry gives.
using I2cGauge = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Reading::level>(Variable(&gaugeLevel)).I2c(0x0042);
}>;


static_assert(I2cGauge::bound.Find<Reading::level>().i2c.hasI2c);
static_assert(I2cGauge::bound.Find<Reading::level>().i2c.address == 0x0042);
static_assert(!Gauge::bound.Find<Reading::level>().i2c.hasI2c);


// A write-only key: a protocol master may write it and never read it. Firmware reads it with Get, which the access mode does not restrict.
uint16 keyStored = 0;
uint32 keyReads = 0;


uint16 ReadKey() {
	keyReads++;
	return keyStored;
}


ResultStatus SetKey(uint16 value) {
	keyStored = value;
	return ResultStatus::ok;
}


enum class Command : uint16 {
	key = 0x0070
};


using Keys = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Command::key>(Computed(&ReadKey, &SetKey)).WriteOnly().Modbus(RegisterTable::Holding, 0x0070);
}>;


// An Atomic() value is copied in a critical section by each neutral read and write: Get, Set and ReadBytes. A batch takes one section
// for the checks and the stores of its Atomic() records.
void TestAtomicCopiesHoldSection() {
	counter = 5;
	uint32 enters = simCriticalEnters;
	SimCheck(Motor::Get<Value::counter>() == 5);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);

	enters = simCriticalEnters;
	SimCheck(Motor::Set<Value::counter>(6) == ResultStatus::ok);
	SimCheck(counter == 6);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);

	enters = simCriticalEnters;
	std::array<uint8, 8> out{};
	SimCheck(Motor::ReadBytes<ByteOrder::big>(0x0030, 0, out) == ResultStatus::ok);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);

	enters = simCriticalEnters;
	std::array<uint8, 8> bytes{ 0, 0, 0, 0, 0, 0, 0, 9 };
	ByteRecord record{ 0x0030, 0, bytes };
	SimCheck(Motor::WriteBatch<ByteOrder::big>(std::span<const ByteRecord>(&record, 1)) == ResultStatus::ok);
	SimCheck(counter == 9);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);
}


// A batch checks its plain records, then its Atomic() records in one section, then stores the Atomic() records in that section, then
// stores the plain ones. The computed set of hold runs with no section open, and after the Atomic() store.
void TestBatchOrderAtomicBetween() {
	counter = 5;
	holdValue = 1;
	holdDepthAtSet = -1;
	uint32 enters = simCriticalEnters;
	std::array<uint8, 8> counterBytes{ 0, 0, 0, 0, 0, 0, 0, 9 };
	std::array<uint8, 2> holdBytes{ 0x00, 0x42 };
	std::array<ByteRecord, 2> records{ ByteRecord{ 0x0030, 0, counterBytes }, ByteRecord{ 0x0050, 0, holdBytes } };
	SimCheck(Motor::WriteBatch<ByteOrder::big>(std::span<const ByteRecord>(records)) == ResultStatus::ok);
	SimCheck(counter == 9);
	SimCheck(holdValue == 0x42);
	SimCheck(holdDepthAtSet == 0);
	SimCheck(simCriticalEnters - enters == 1);
	SimCheck(simCriticalDepth == 0);
}


// A batch whose plain record fails its check writes nothing: the Atomic() record and the computed set stay as they were.
void TestBatchFailingCheckWritesNothing() {
	counter = 5;
	holdValue = 1;
	holdDepthAtSet = -1;
	std::array<uint8, 2> setpointBytes{ 0x07, 0xD0 };
	std::array<uint8, 8> counterBytes{ 0, 0, 0, 0, 0, 0, 0, 9 };
	std::array<uint8, 2> holdBytes{ 0x00, 0x42 };
	std::array<ByteRecord, 3> records{ ByteRecord{ 0x0010, 0, setpointBytes }, ByteRecord{ 0x0030, 0, counterBytes }, ByteRecord{ 0x0050, 0, holdBytes } };
	SimCheck(Motor::WriteBatch<ByteOrder::big>(std::span<const ByteRecord>(records)) == ResultStatus::invalidData);
	SimCheck(counter == 5);
	SimCheck(holdValue == 1);
	SimCheck(holdDepthAtSet == -1);
	SimCheck(simCriticalDepth == 0);
}


int main() {
	TestAtomicCopiesHoldSection();
	TestBatchOrderAtomicBetween();
	TestBatchFailingCheckWritesNothing();
	// Typed access.
	setpoint = 0x1234;
	SimCheck(Motor::Get<Value::setpoint>() == 0x1234);
	SimCheck(Motor::Set<Value::setpoint>(500) == ResultStatus::ok);
	SimCheck(setpoint == 500);
	SimCheck(Motor::Set<Value::setpoint>(2000) == ResultStatus::invalidData);
	SimCheck(setpoint == 500);
	SimCheck(Motor::Set<Value::rampMs>(50) == ResultStatus::invalidData);
	SimCheck(Motor::Set<Value::rampMs>(200) == ResultStatus::ok);
	SimCheck(Motor::Set<Value::temperature>(1) == ResultStatus::accessError);
	SimCheck(Motor::Get<Value::temperature>() == -2);

	// A read-only entry over a writable source: the access mode governs the Modbus placements, so firmware Set stores.
	SimCheck(Gauge::Set<Reading::level>(9) == ResultStatus::ok);
	SimCheck(gaugeLevel == 9);
	SimCheck(Gauge::Get<Reading::level>() == 9);

	// A write-only key: a protocol read is accessError and calls no getter; a protocol write stores the value. Get reads it and Set
	// stores it, since the access mode does not restrict firmware.
	std::array<uint8, 2> keyOut{};
	SimCheck(Keys::ReadBytes<ByteOrder::big>(0x0070, 0, keyOut) == ResultStatus::accessError);
	SimCheck(keyReads == 0);
	std::array<uint8, 2> keyIn{ 0x12, 0x34 };
	SimCheck(Keys::WriteBytes<ByteOrder::big>(0x0070, 0, keyIn) == ResultStatus::ok);
	SimCheck(keyStored == 0x1234);
	SimCheck(Keys::Get<Command::key>() == 0x1234);
	SimCheck(keyReads == 1);
	SimCheck(Keys::Set<Command::key>(0x0042) == ResultStatus::ok);
	SimCheck(keyStored == 0x0042);
	std::array<ByteRecord, 1> keyRecord{ ByteRecord{ 0x0070, 0, keyIn } };
	SimCheck(Keys::WriteBatch<ByteOrder::big>(std::span<const ByteRecord>(keyRecord)) == ResultStatus::ok);
	SimCheck(keyStored == 0x1234);
	SimCheck(Keys::InfoAt(0).access == RegisterAccess::Write);

	// Read whole and part of a value, in both byte orders.
	setpoint = 0x1234;
	std::array<uint8, 2> out{};
	SimCheck(Motor::ReadBytes<ByteOrder::big>(0x0010, 0, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x12 && out[1] == 0x34);
	SimCheck(Motor::ReadBytes<ByteOrder::little>(0x0010, 0, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x34 && out[1] == 0x12);
	SimCheck(Motor::ReadBytes<ByteOrder::big>(0x9999, 0, out) == ResultStatus::badAddress);
	SimCheck(Motor::ReadBytes<ByteOrder::big>(0x0010, 1, out) == ResultStatus::badAddress);

	rampMs = 0x0A0B0C0D;
	std::array<uint8, 2> part{};
	SimCheck(Motor::ReadBytes<ByteOrder::big>(0x0020, 2, part) == ResultStatus::ok);
	SimCheck(part[0] == 0x0C && part[1] == 0x0D);

	// A computed value is read through its function.
	std::array<uint8, 2> temperatureBytes{};
	SimCheck(Motor::ReadBytes<ByteOrder::big>(0x0011, 0, temperatureBytes) == ResultStatus::ok);
	SimCheck(temperatureBytes[0] == 0xFF && temperatureBytes[1] == 0xFE);

	// A whole write stores the value; a partial write of a scalar is a bad address.
	std::array<uint8, 2> wholeSetpoint{ 0x02, 0x00 };
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0010, 0, wholeSetpoint) == ResultStatus::ok);
	SimCheck(setpoint == 512);
	std::array<uint8, 2> partWrite{ 1, 2 };
	rampMs = 300;
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0020, 2, partWrite) == ResultStatus::badAddress);
	SimCheck(rampMs == 300);

	// A write past the value is a bad address; a write rejected by a range or a check stores nothing.
	std::array<uint8, 4> rampBytes{ 0, 0, 0, 50 };
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0020, 0, rampBytes) == ResultStatus::invalidData);
	SimCheck(rampMs == 300);
	std::array<uint8, 2> overSetpoint{ 0x07, 0xD0 };
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0010, 0, overSetpoint) == ResultStatus::invalidData);
	SimCheck(setpoint == 512);
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0011, 0, wholeSetpoint) == ResultStatus::accessError);

	// A partial write of an array merges the covered bytes with the current value.
	steps = { 1, 2, 3 };
	std::array<uint8, 2> middle{ 0x00, 0x09 };
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0040, 2, middle) == ResultStatus::ok);
	SimCheck(steps[0] == 1 && steps[1] == 9 && steps[2] == 3);
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0040, 5, middle) == ResultStatus::badAddress);

	// A set function that fails leaves the value as it was.
	holdValue = 1;
	std::array<uint8, 2> failing{ 0xFF, 0xFF };
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0050, 0, failing) == ResultStatus::error);
	SimCheck(holdValue == 1);
	std::array<uint8, 2> good{ 0x00, 0x07 };
	SimCheck(Motor::WriteBytes<ByteOrder::big>(0x0050, 0, good) == ResultStatus::ok);
	SimCheck(holdValue == 7);

	// Lookup by id and the description of each entry.
	SimCheck(Motor::IndexOf(0x0030) == 4);
	SimCheck(Motor::IndexOf(0x0050) == 6);
	SimCheck(Motor::IndexOf(0x9999) == Motor::count);

	ValueInfo first = Motor::InfoAt(0);
	SimCheck(first.id == 0x0010);
	SimCheck(first.size == 2);
	SimCheck(first.access == RegisterAccess::ReadWrite);
	SimCheck(first.hasModbus);

	ValueInfo temperature = Motor::InfoAt(1);
	SimCheck(temperature.access == RegisterAccess::Read);
	SimCheck(temperature.hasModbus);

	ValueInfo counterInfo = Motor::InfoAt(4);
	SimCheck(counterInfo.size == 8);
	SimCheck(!counterInfo.hasModbus);

	std::printf("register map binding: %d failed checks\n", simFailures);
	return simFailures;
}
