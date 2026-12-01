#include "MotorDescription.h"
#include "SimCheck.h"
#include "FakeGpio.h"
#include "FakeLine.h"
#include <Drivers/Interface/Modbus/ModbusClient.h>
#include <Drivers/Interface/Modbus/ModbusRemote.h>
#include <Drivers/Interface/Modbus/ModbusView.h>
#include <Drivers/Interface/Modbus/RTU/RtuFramer.h>
#include <Drivers/Interface/Modbus/RTU/RtuTransport.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include <Utilities/Data/RegisterMap/RegisterMapRemote.h>
#include <array>
#include <type_traits>


// The snippets of the ModbusView wiki page, checked. The view is served from the shared form of MotorDescription, and the remote is
// checked by its types only: no request is sent.


uint16 setpoint = 0;
bool relay = false;
std::array<uint16, 2> steps{ 1, 2 };
std::array<bool, 3> lamps{ false, false, false };
bool contact = true;


bool CheckSetpoint(uint16 value) {
	return value <= 1000;
}


int16 ReadTemperature() {
	return -2;
}


bool ReadContact() {
	return contact;
}


using MotorMap = RegisterMapBinding<MotorDescription, +[] {
	return BindingBuilder<MotorDescription>()
		.Source<Value::setpoint>(Variable(&setpoint, &CheckSetpoint))
		.Source<Value::temperature>(Computed(&ReadTemperature))
		.Source<Value::relay>(Variable(&relay))
		.Source<Value::contact>(Computed(&ReadContact))
		.Source<Value::steps>(Variable(&steps))
		.Source<Value::lamps>(Variable(&lamps));
}>;


using Link = RtuTransport<FakeLine, FakeGpio, +[] {
	return RtuBuilder()
		.Clock<&SimClockUs>();
}>;


using Plc = ModbusClient<Link, RtuFramer, +[] {
	return ClientBuilder()
		.SlaveAddress(1)
		.Timeout(500)
		.Retries(2);
}>;


void WikiView() {
	using View = ModbusView<MotorMap>;

	setpoint = 0x012C;
	std::array<uint8, 2> bytes{};
	ResultStatus status = View::ReadBytes(RegisterTable::Holding, 0x0010, 2, bytes);
	SIM_EXPECT(status == ResultStatus::ok);
	SIM_EXPECT(bytes[0] == 0x01 && bytes[1] == 0x2C);
}


void WikiBits() {
	using View = ModbusView<MotorMap>;

	std::array<bool, 3> bits{};
	SIM_EXPECT(View::ReadBits(RegisterTable::Coil, 0x0010, bits) == ResultStatus::ok);

	lamps = { false, false, false };
	std::array<uint8, 1> packed{ 0x05 };
	SIM_EXPECT(View::WritePackedBits(RegisterTable::Coil, 0x0010, 3, packed) == ResultStatus::ok);
	SIM_EXPECT(lamps[0] && !lamps[1] && lamps[2]);
}


void WikiRemote() {
	FakeLine line;
	Link link(line);
	Plc plc(link);
	ModbusRemote<MotorDescription, Plc> remote(plc);
	static_assert(std::is_same_v<decltype(Read<Value::setpoint>(remote)), Result<uint16>>);
	static_assert(std::is_same_v<decltype(Write<Value::setpoint>(remote, 300)), ResultStatus>);
}


int main() {
	WikiView();
	WikiBits();
	WikiRemote();
	return SimFinish("TestModbusViewWiki");
}
