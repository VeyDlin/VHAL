#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>
#include <type_traits>


// The shared form: a description with no sources, and a binding that gives the sources. The results must match the device form
// of TestRegisterMapBinding. The expectations are written by hand, not from the code under test.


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


ResultStatus SetHold(uint16 value) {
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


using MotorDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011)
		.Entry<Value::state, uint8>().ReadOnly()
		.Entry<Value::rampMs, uint32>().Range(100, 60000).Modbus(RegisterTable::Holding, 0x0020)
		.Entry<Value::counter, uint64>().Atomic()
		.Entry<Value::steps, std::array<uint16, 3>>()
		.Entry<Value::hold, uint16>();
}>;


using MotorMap = RegisterMapBinding<MotorDescription, +[] {
	return BindingBuilder()
		.Source<Value::setpoint>(Variable(&setpoint, &CheckSetpoint))
		.Source<Value::temperature>(Computed(&ReadTemperature))
		.Source<Value::state>(Computed(&ReadState))
		.Source<Value::rampMs>(Variable(&rampMs))
		.Source<Value::counter>(Variable(&counter))
		.Source<Value::steps>(Variable(&steps))
		.Source<Value::hold>(Computed(&ReadHold, &SetHold));
}>;


// The shared form's Atomic() follows a source, and the entry is atomic with no Atomic() on its description.
using SourceAtomicDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::counter, uint64>()
		.Entry<Value::setpoint, uint16>();
}>;


uint64 sourceCounter = 0;
using SourceAtomicMap = RegisterMapBinding<SourceAtomicDescription, +[] {
	return BindingBuilder()
		.Source<Value::counter>(Variable(&sourceCounter)).Atomic()
		.Source<Value::setpoint>(Variable(&setpoint));
}>;


static_assert(RegisterMapNth<0, SourceAtomicMap::Merged::ListType>::type::AtomicStep::isAtomic, "a source's Atomic() is dropped in the merged entry");
static_assert(!RegisterMapNth<1, SourceAtomicMap::Merged::ListType>::type::AtomicStep::isAtomic, "an entry without Atomic() is atomic");


// A set function that is busy fails the write pass, and the neutral API reports that as error.
ResultStatus SetBusy([[maybe_unused]] uint16 value) {
	return ResultStatus::busy;
}


using BusyDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::hold, uint16>().Modbus(RegisterTable::Holding, 0x0050);
}>;


using BusyMap = RegisterMapBinding<BusyDescription, +[] {
	return BindingBuilder()
		.Source<Value::hold>(Computed(&ReadHold, &SetBusy));
}>;


using ArrayDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::steps, std::array<uint16, 3>>().Modbus(RegisterTable::Holding, 0x0060);
}>;


using ArrayMap = RegisterMapBinding<ArrayDescription, +[] {
	return BindingBuilder()
		.Source<Value::steps>(Variable(&steps));
}>;


static_assert(MotorDescription::isDescribed);
static_assert(!MotorDescription::isBound);
static_assert(!BoundRegisterMap<MotorDescription>);
static_assert(DescribedRegisterMap<MotorDescription>);
static_assert(BoundRegisterMap<MotorMap>);
static_assert(MotorMap::count == 7);
static_assert(std::is_same_v<MotorMap::TypeOf<Value::rampMs>, uint32>);


int main() {
	setpoint = 0x1234;
	SimCheck(MotorMap::Get<Value::setpoint>() == 0x1234);
	SimCheck(MotorMap::Set<Value::setpoint>(2000) == ResultStatus::invalidData);
	SimCheck(MotorMap::Set<Value::setpoint>(300) == ResultStatus::ok);
	SimCheck(setpoint == 300);
	SimCheck(MotorMap::Set<Value::temperature>(1) == ResultStatus::accessError);

	std::array<uint8, 2> out{};
	SimCheck(MotorMap::ReadBytes<ByteOrder::big>(0x0010, 0, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x01 && out[1] == 0x2C);

	std::array<uint8, 2> temperatureBytes{};
	SimCheck(MotorMap::ReadBytes<ByteOrder::big>(0x0011, 0, temperatureBytes) == ResultStatus::ok);
	SimCheck(temperatureBytes[0] == 0xFF && temperatureBytes[1] == 0xFE);

	std::array<uint8, 2> partWrite{ 1, 2 };
	rampMs = 300;
	SimCheck(MotorMap::WriteBytes<ByteOrder::big>(0x0020, 2, partWrite) == ResultStatus::badAddress);
	SimCheck(rampMs == 300);

	// The shared form has the range of its description, checked on a write.
	std::array<uint8, 4> tooSmall{ 0, 0, 0, 50 };
	SimCheck(MotorMap::WriteBytes<ByteOrder::big>(0x0020, 0, tooSmall) == ResultStatus::invalidData);
	SimCheck(rampMs == 300);

	SimCheck(MotorMap::IndexOf(0x0040) == 5);
	SimCheck(MotorMap::InfoAt(3).id == 0x0020);
	SimCheck(MotorMap::InfoAt(3).size == 4);

	std::array<uint8, 2> busyBytes{ 0, 1 };
	SimCheck(BusyMap::WriteBytes<ByteOrder::big>(0x0050, 0, busyBytes) == ResultStatus::error);

	// A write of no bytes to an array is refused: it is not a write of any part of the value.
	std::array<uint8, 0> noBytes{};
	SimCheck(ArrayMap::WriteBytes<ByteOrder::big>(static_cast<uint16>(Value::steps), 0, noBytes) == ResultStatus::badAddress);
	SimCheck(steps[0] == 1 && steps[1] == 2 && steps[2] == 3);

	std::printf("register map shared form: %d failed checks\n", simFailures);
	return simFailures;
}
