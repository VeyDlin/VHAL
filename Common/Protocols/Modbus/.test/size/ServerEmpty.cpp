#include "ProbeLink.h"
#include <Protocols/Modbus/ModbusServer.h>
#include <Protocols/Modbus/RTU/RtuFramer.h>
#include <Utilities/Data/RegisterMap/RegisterView.h>


// The server with no entries: the framing, Process and the exception replies. No function code is enabled.
using View = RegisterView<+[] {
	return RegisterViewBuilder();
}>;


using Server = ModbusServer<ProbeLink, RtuFramer, View, +[] {
	return ServerBuilder()
		.SlaveAddress(1);
}>;


Server probeServer(probeLink);


void ProbeRun() {
	probeServer.Process();
}
