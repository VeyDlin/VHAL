#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <array>
#include <cstddef>
#include <cstdio>
#include <type_traits>


// The snippets of the RegisterMap wiki page, each in its own namespace, so they compile as written. A check follows each snippet.
// The access rule of the page is checked where the page states it: Get reads a write-only value, Set refuses a value with no writable source.


namespace WikiDevice {
enum class Value : uint16 {
	setpoint = 0x0010,
	temperature = 0x0011,
	state = 0x0012
};

uint16 setpoint = 0;

bool CheckSetpoint(uint16 value) {
	return value <= 1000;
}

int16 ReadTemperature() {
	return -2;
}

uint8 ReadState() {
	return 7;
}

using Motor = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint>(Variable(&setpoint, &CheckSetpoint)).Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::temperature>(Computed(&ReadTemperature)).Modbus(RegisterTable::Input, 0x0011)
		.Entry<Value::state>(Computed(&ReadState));
}>;

static_assert(BoundRegisterMap<Motor>);
static_assert(Motor::count == 3);
static_assert(std::is_same_v<Motor::TypeOf<Value::setpoint>, uint16>);
}


namespace WikiShared {
enum class Value : uint16 {
	setpoint = 0x0010,
	temperature = 0x0011,
	state = 0x0012
};

uint16 setpoint = 0;

bool CheckSetpoint(uint16 value) {
	return value <= 1000;
}

int16 ReadTemperature() {
	return -2;
}

uint8 ReadState() {
	return 7;
}

using MotorDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011)
		.Entry<Value::state, uint8>().ReadOnly();
}>;

using MotorMap = RegisterMapBinding<MotorDescription, +[] {
	return BindingBuilder<MotorDescription>()
		.Source<Value::setpoint>(Variable(&setpoint, &CheckSetpoint))
		.Source<Value::temperature>(Computed(&ReadTemperature))
		.Source<Value::state>(Computed(&ReadState));
}>;

static_assert(DescribedRegisterMap<MotorDescription>);
static_assert(!BoundRegisterMap<MotorDescription>);
static_assert(BoundRegisterMap<MotorMap>);
}


namespace WikiAccess {
using Motor = WikiDevice::Motor;
using Value = WikiDevice::Value;


int Run() {
	WikiDevice::setpoint = 0;
	uint16 now = Motor::Get<Value::setpoint>();
	SimCheck(now == 0);
	ResultStatus status = Motor::Set<Value::setpoint>(300);
	SimCheck(status == ResultStatus::ok);
	SimCheck(WikiDevice::setpoint == 300);
	SimCheck(Motor::Set<Value::setpoint>(2000) == ResultStatus::invalidData);
	SimCheck(Motor::Set<Value::temperature>(1) == ResultStatus::accessError);
	SimCheck(Motor::Get<Value::temperature>() == -2);

	std::array<uint8, 2> out{};
	ResultStatus read = Motor::ReadBytes<ByteOrder::big>(0x0010, 0, out);
	SimCheck(read == ResultStatus::ok);
	SimCheck(out[0] == 0x01 && out[1] == 0x2C);

	WikiDevice::setpoint = 0;
	std::array<uint8, 2> newSetpoint{ 0x01, 0x2C };
	std::array<ByteRecord, 1> batch{ ByteRecord{ 0x0010, 0, newSetpoint } };
	ResultStatus written = Motor::WriteBatch<ByteOrder::big>(batch);
	SimCheck(written == ResultStatus::ok);
	SimCheck(WikiDevice::setpoint == 300);

	std::size_t index = Motor::IndexOf(0x0011);
	SimCheck(index == 1);
	SimCheck(Motor::IndexOf(0x0099) == Motor::count);
	return 0;
}
}


int main() {
	WikiAccess::Run();
	std::printf("register map wiki: %d failed checks\n", simFailures);
	return simFailures;
}
