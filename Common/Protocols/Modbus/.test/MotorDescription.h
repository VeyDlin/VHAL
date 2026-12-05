#pragma once
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <Utilities/DataTypes.h>
#include <array>


// The shared description of a small motor, with no sources: the server's binding and the client both take it. The client-only test
// includes this header and no source, so the remote is built from the description alone.


enum class Value : uint16 {
	setpoint = 0x0010,
	temperature = 0x0011,
	relay = 0x0012,
	contact = 0x0013,
	steps = 0x0020,
	lamps = 0x0030
};


using MotorDescription = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Input, 0x0011)
		.Entry<Value::relay, bool>().Modbus(RegisterTable::Coil, 0x0000)
		.Entry<Value::contact, bool>().ReadOnly().Modbus(RegisterTable::Discrete, 0x0000)
		.Entry<Value::steps, std::array<uint16, 2>>().Modbus(RegisterTable::Holding, 0x0020)
		.Entry<Value::lamps, std::array<bool, 3>>().Modbus(RegisterTable::Coil, 0x0010);
}>;
