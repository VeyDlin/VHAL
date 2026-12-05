#include "ProbeLink.h"
#include <Protocols/Modbus/ModbusServer.h>
#include <Protocols/Modbus/RTU/RtuFramer.h>
#include <Utilities/Data/RegisterMap/RegisterView.h>


// Discrete inputs only: function code 02.
bool ProbeDiscreteInput();


using View = RegisterView<+[] {
	return RegisterViewBuilder()
		.DiscreteInputs(0x0000, Computed(&ProbeDiscreteInput));
}>;


using Server = ModbusServer<ProbeLink, RtuFramer, View, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


Server probeServer(probeLink);


void ProbeRun() {
	probeServer.Process();
}
