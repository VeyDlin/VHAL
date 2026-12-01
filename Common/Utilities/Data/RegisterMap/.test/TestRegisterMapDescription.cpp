#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>
#include <type_traits>


// The shared description of a motor, in the form a PC compiles. Its expectations are written by hand, not from the code.

enum class Value : uint16 {
	setpoint = 0x0010,
	temperature = 0x0011,
	state = 0x0012,
	rampMs = 0x0020,
	counter = 0x0030,
	flags = 0x0040,
	steps = 0x0050
};


using MotorDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011)
		.Entry<Value::state, uint8>().ReadOnly()
		.Entry<Value::rampMs, uint32>().Range(100, 60000).Modbus(RegisterTable::Holding, 0x0020)
		.Entry<Value::counter, uint64>().Atomic().Modbus(RegisterTable::Holding, 0x0030)
		.Entry<Value::flags, std::array<bool, 4>>().Modbus(RegisterTable::Coil, 0x0000)
		.Entry<Value::steps, std::array<uint16, 3>>().Range(0, 1000).Modbus(RegisterTable::Holding, 0x0040);
}>;


static_assert(MotorDescription::isDescribed);
static_assert(!MotorDescription::isBound);
static_assert(MotorDescription::count == 7);

static_assert(std::is_same_v<MotorDescription::TypeOf<Value::setpoint>, uint16>);
static_assert(std::is_same_v<MotorDescription::TypeOf<Value::temperature>, int16>);
static_assert(std::is_same_v<MotorDescription::TypeOf<Value::rampMs>, uint32>);
static_assert(std::is_same_v<MotorDescription::TypeOf<Value::counter>, uint64>);
static_assert(std::is_same_v<MotorDescription::TypeOf<Value::flags>, std::array<bool, 4>>);
static_assert(std::is_same_v<MotorDescription::TypeOf<Value::steps>, std::array<uint16, 3>>);

static_assert(MotorDescription::Find<Value::setpoint>().access == RegisterAccess::ReadWrite);
static_assert(MotorDescription::Find<Value::temperature>().access == RegisterAccess::Read);
static_assert(MotorDescription::Find<Value::state>().access == RegisterAccess::Read);
static_assert(!MotorDescription::Find<Value::state>().modbus.hasModbus);

static_assert(MotorDescription::Find<Value::setpoint>().modbus.hasModbus);
static_assert(MotorDescription::Find<Value::setpoint>().modbus.table == RegisterTable::Holding);
static_assert(MotorDescription::Find<Value::setpoint>().modbus.address == 0x0010);
static_assert(MotorDescription::Find<Value::temperature>().modbus.table == RegisterTable::Input);
static_assert(MotorDescription::Find<Value::temperature>().modbus.address == 0x0011);

static_assert(MotorDescription::Find<Value::rampMs>().range.hasRange);
static_assert(MotorDescription::Find<Value::rampMs>().range.min == 100);
static_assert(MotorDescription::Find<Value::rampMs>().range.max == 60000);
static_assert(!MotorDescription::Find<Value::setpoint>().range.hasRange);

static_assert(MotorDescription::Find<Value::counter>().atomic.isAtomic);
static_assert(!MotorDescription::Find<Value::setpoint>().atomic.isAtomic);

static_assert(MotorDescription::Find<Value::flags>().modbus.table == RegisterTable::Coil);
static_assert(MotorDescription::Find<Value::steps>().range.max == 1000);


int main() {
	SimCheck(MotorDescription::Find<Value::counter>().modbus.address == 0x0030);
	SimCheck(MotorDescription::Find<Value::rampMs>().range.min == 100);
	std::printf("register map description: %d failed checks\n", simFailures);
	return simFailures;
}
