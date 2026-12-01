#include "MotorDescription.h"
#include "SimCheck.h"
#include "FakeGpio.h"
#include "FakeLine.h"
#include <Drivers/Interface/Modbus/ModbusClient.h>
#include <Drivers/Interface/Modbus/ModbusRemote.h>
#include <Drivers/Interface/Modbus/RTU/RtuFramer.h>
#include <Drivers/Interface/Modbus/RTU/RtuTransport.h>
#include <Utilities/Data/RegisterMap/RegisterMapRemote.h>
#include <type_traits>


// The client alone: a remote built from the description, with no server and no source. The file names every remote read and write
// by its address, which instantiates each one. The link of this program needs no definition of a source: a source reference would
// fail it.


using Link = RtuTransport<FakeLine, FakeGpio, +[] {
	return RtuBuilder()
		.Clock<&SimClockUs>();
}>;


using Plc = ModbusClient<Link, RtuFramer, +[] {
	return ClientBuilder()
		.SlaveAddress(1)
		.Timeout(50)
		.Retries(0);
}>;


using Remote = ModbusRemote<MotorDescription, Plc>;


static_assert(RegisterMapRemote<Remote>);
static_assert(std::is_same_v<Remote::TypeOf<Value::setpoint>, uint16>);
static_assert(std::is_same_v<Remote::TypeOf<Value::lamps>, std::array<bool, 3>>);


int main() {
	(void)&Remote::Read<Value::setpoint>;
	(void)&Remote::Read<Value::temperature>;
	(void)&Remote::Read<Value::relay>;
	(void)&Remote::Read<Value::contact>;
	(void)&Remote::Read<Value::steps>;
	(void)&Remote::Read<Value::lamps>;
	(void)&Remote::Write<Value::setpoint>;
	(void)&Remote::Write<Value::relay>;
	(void)&Remote::Write<Value::steps>;
	(void)&Remote::Write<Value::lamps>;
	Result<uint16> (*readFree)(Remote&) = &Read<Value::setpoint, Remote>;
	ResultStatus (*writeFree)(Remote&, uint16) = &Write<Value::setpoint, Remote>;
	(void)readFree;
	(void)writeFree;
	return SimFinish("TestModbusRemoteClientOnly");
}
