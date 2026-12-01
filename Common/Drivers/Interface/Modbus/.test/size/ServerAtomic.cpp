#include "ProbeLink.h"
#include <Drivers/Interface/Modbus/ModbusServer.h>
#include <Drivers/Interface/Modbus/ModbusView.h>
#include <Drivers/Interface/Modbus/RTU/RtuFramer.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


// Holding registers, one Atomic() variable beside one computed value: function codes 03, 06 and 10. The Atomic() step is the cost of
// the order of a write, measured against the same map without it (ServerAtomicOff, not in the folder).
extern uint16 probeHolding;
uint16 ProbeRead();
ResultStatus ProbeWrite(uint16 value);


enum class Probe : uint16 {
	holding = 0x0000,
	computed = 0x0001
};


using View = ModbusView<RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Probe::holding>(Variable(&probeHolding)).Atomic().Modbus(RegisterTable::Holding, 0x0000)
		.Entry<Probe::computed>(Computed(&ProbeRead, &ProbeWrite)).Modbus(RegisterTable::Holding, 0x0001);
}>>;


using Server = ModbusServer<ProbeLink, RtuFramer, View, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


Server probeServer(probeLink);


void ProbeRun() {
	probeServer.Process();
}
