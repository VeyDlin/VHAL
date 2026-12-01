#include "MotorDescription.h"
#include "SimCheck.h"
#include "FakeGpio.h"
#include "FakeLine.h"
#include <Drivers/Interface/Modbus/ModbusClient.h>
#include <Drivers/Interface/Modbus/ModbusRemote.h>
#include <Drivers/Interface/Modbus/ModbusServer.h>
#include <Drivers/Interface/Modbus/ModbusView.h>
#include <Drivers/Interface/Modbus/RTU/RtuFramer.h>
#include <Drivers/Interface/Modbus/RTU/RtuTransport.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include <Utilities/Data/RegisterMap/RegisterMapRemote.h>
#include <array>
#include <cstddef>
#include <type_traits>


// The Modbus remote over the loopback: a server with the shared binding of MotorDescription answers the remote's reads and writes
// through the real RTU transport. Each value the remote reads or writes is checked against the server's source.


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
		.Timeout(50)
		.Retries(0);
}>;


using Server = ModbusServer<Link, RtuFramer, ModbusView<MotorMap>, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


using Remote = ModbusRemote<MotorDescription, Plc>;


// The view takes the shared form, and the description alone is not a bound map.
static_assert(BoundRegisterMap<MotorMap>);
static_assert(!BoundRegisterMap<MotorDescription>);
static_assert(std::is_same_v<ModbusView<MotorMap>::ListType, MotorMap::Merged::ListType>);


Server* loopServer = nullptr;
bool loopBusy = false;


// The server runs whenever simulated time advances, as in the loopback test. The busy flag stops it from running inside its own call.
void LoopbackHook() {
	if (loopBusy || loopServer == nullptr) {
		return;
	}

	loopBusy = true;
	loopServer->Process();
	loopBusy = false;
}


void SetLine(FakeLine& line) {
	FakeLine::Parameters parameters;
	parameters.baudRate = 9600;
	line.SetParameters(parameters);
}


void ResetState() {
	simNowUs = 1000000;
	simCriticalDepth = 0;
	setpoint = 0;
	relay = false;
	steps = { 1, 2 };
	lamps = { false, false, false };
	loopServer = nullptr;
	loopBusy = false;
	simIdle = nullptr;
}


// The remote's reads and writes over the wire, one of each kind: an input register, a holding register, two holding registers, a coil,
// three coils, a discrete input. A refused write comes back as the server's error, and leaves the source as it was.
void TestRemoteOverTheWire() {
	ResetState();
	FakeLine clientLine;
	FakeLine serverLine;
	SetLine(clientLine);
	SetLine(serverLine);
	FakeLine::Wire(clientLine, serverLine);
	Link clientLink(clientLine);
	Link serverLink(serverLine);
	SIM_EXPECT(clientLink.Begin() == ResultStatus::ok);
	SIM_EXPECT(serverLink.Begin() == ResultStatus::ok);
	Server server(serverLink);
	loopServer = &server;
	simIdle = &LoopbackHook;
	Plc plc(clientLink);
	Remote remote(plc);

	Result<int16> temperature = Read<Value::temperature>(remote);
	SIM_EXPECT(temperature.IsOk() && temperature.Value() == -2);

	SIM_EXPECT(Write<Value::setpoint>(remote, 300) == ResultStatus::ok);
	SIM_EXPECT(setpoint == 300);
	Result<uint16> setpointBack = Read<Value::setpoint>(remote);
	SIM_EXPECT(setpointBack.IsOk() && setpointBack.Value() == 300);

	SIM_EXPECT(Write<Value::steps>(remote, std::array<uint16, 2>{ 7, 8 }) == ResultStatus::ok);
	SIM_EXPECT(steps[0] == 7 && steps[1] == 8);
	Result<std::array<uint16, 2>> stepsBack = Read<Value::steps>(remote);
	SIM_EXPECT(stepsBack.IsOk() && stepsBack.Value()[0] == 7 && stepsBack.Value()[1] == 8);

	SIM_EXPECT(Write<Value::relay>(remote, true) == ResultStatus::ok);
	SIM_EXPECT(relay);
	Result<bool> relayBack = Read<Value::relay>(remote);
	SIM_EXPECT(relayBack.IsOk() && relayBack.Value());

	SIM_EXPECT(Write<Value::lamps>(remote, std::array<bool, 3>{ true, false, true }) == ResultStatus::ok);
	SIM_EXPECT(lamps[0] && !lamps[1] && lamps[2]);
	Result<std::array<bool, 3>> lampsBack = Read<Value::lamps>(remote);
	SIM_EXPECT(lampsBack.IsOk() && lampsBack.Value()[0] && !lampsBack.Value()[1] && lampsBack.Value()[2]);

	Result<bool> contactValue = Read<Value::contact>(remote);
	SIM_EXPECT(contactValue.IsOk() && contactValue.Value());

	SIM_EXPECT(Write<Value::setpoint>(remote, 2000) == ResultStatus::error);
	SIM_EXPECT(setpoint == 300);

	simIdle = nullptr;
	loopServer = nullptr;
}


int main() {
	TestRemoteOverTheWire();
	return SimFinish("TestModbusRemote");
}
