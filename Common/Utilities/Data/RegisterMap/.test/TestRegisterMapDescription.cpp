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


// The I2C placement: the address of a value on an I2C slave. An entry with no I2c step has none, and a step beside a Modbus one keeps both.
using I2cDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().I2c(0x0010)
		.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011).I2c(0x0012)
		.Entry<Value::state, uint8>().ReadOnly();
}>;


static_assert(I2cDescription::Find<Value::setpoint>().i2c.hasI2c);
static_assert(I2cDescription::Find<Value::setpoint>().i2c.address == 0x0010);
static_assert(!I2cDescription::Find<Value::setpoint>().modbus.hasModbus);

static_assert(I2cDescription::Find<Value::temperature>().i2c.hasI2c);
static_assert(I2cDescription::Find<Value::temperature>().i2c.address == 0x0012);
static_assert(I2cDescription::Find<Value::temperature>().modbus.hasModbus);
static_assert(I2cDescription::Find<Value::temperature>().modbus.address == 0x0011);

static_assert(!I2cDescription::Find<Value::state>().i2c.hasI2c);
static_assert(!MotorDescription::Find<Value::setpoint>().i2c.hasI2c);
static_assert(I2cDescription::EntryOf<Value::setpoint>::I2cStep::hasI2c);
static_assert(!MotorDescription::EntryOf<Value::setpoint>::I2cStep::hasI2c);


// The edge of the I2C map: a uint8 at 0xFFFF and an int32 at 0xFFFC are the last placements that fit. The last byte of each is at 0xFFFF.
using I2cEdgeDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::state, uint8>().ReadOnly().I2c(0xFFFF)
		.Entry<Value::counter, int32>().I2c(0xFFFC);
}>;


static_assert(I2cEdgeDescription::Find<Value::state>().i2c.address == 0xFFFFU);
static_assert(I2cEdgeDescription::Find<Value::counter>().i2c.address == 0xFFFCU);


// A repeated I2c replaces the earlier placement, as Modbus does: the last step sets the address.
using I2cRepeatedDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().I2c(0x0010).I2c(0x0020);
}>;


static_assert(I2cRepeatedDescription::Find<Value::setpoint>().i2c.address == 0x0020U);


// The same kind of description with the lambda alone as the template argument.
using BareDescription = RegisterMapDescription<[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().Modbus(RegisterTable::Holding, 0x0010);
}>;


int main() {
	SimCheck(BareDescription::Find<Value::setpoint>().modbus.address == 0x0010);
	SimCheck(MotorDescription::Find<Value::counter>().modbus.address == 0x0030);
	SimCheck(MotorDescription::Find<Value::rampMs>().range.min == 100);
	SimCheck(I2cDescription::Find<Value::setpoint>().i2c.address == 0x0010);
	SimCheck(I2cDescription::Find<Value::temperature>().modbus.address == 0x0011);
	SimCheck(!I2cDescription::Find<Value::state>().i2c.hasI2c);
	std::printf("register map description: %d failed checks\n", simFailures);
	return simFailures;
}
