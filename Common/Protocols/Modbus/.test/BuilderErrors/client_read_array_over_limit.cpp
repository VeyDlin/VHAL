// expect: FC 03 reads at most 125 registers
#include "../ScriptedLink.h"
#include <Protocols/Modbus/ModbusClient.h>
#include <Protocols/Modbus/RTU/RtuFramer.h>
#include <array>


using Plc = ModbusClient<ScriptedLink, RtuFramer, +[] {
	return ClientBuilder()
		.SlaveAddress(1);
}>;


void Probe(Plc& plc) {
	std::array<uint16, 126> values{};
	plc.ReadHoldingRegisters(0x0000, values);
}
