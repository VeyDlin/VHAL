#include <VHAL.h>
#include "ScriptedF4Adapter.h"
#include <Drivers/Interface/USB/.test/AdapterRules.h>


// The fixture of the F4 port: the adapter, the endpoints the hardware has, and what the port does not support. Each false trait states
// the reason; the rules it guards are skipped on this port, and the rest run.
struct F4Fixture {
	using Adapter = ScriptedF4Adapter;
	static constexpr uint8 HardwareEndpointCount = SimOtgFsFamily::EndpointCount;
	// The model raises no bus error for the host to script. The core has no CRC error to report, and the port reports its own faults.
	static constexpr bool ScriptsBusErrors = false;
	// The port refuses isochronous endpoints with notSupported (USBDwc2.h, "Implemented"), so the isochronous rules do not apply.
	static constexpr bool SupportsIsochronous = false;
	// The core has one buffer per endpoint direction, and the port refuses a double-buffer request with notSupported.
	static constexpr bool SupportsDoubleBuffer = false;
	// The two directions of a number have one register each on this core. The shared-register rules describe fsdev.
	static constexpr bool SharesNumberRegister = false;
	// The port keeps the full buffer table and ignores SetHighestEndpointNumber() (the contract's default), so the table rules do not apply.
	static constexpr bool HasHighestEndpointTable = false;
	// A second RemoteWakeup() during a driven resume returns ok and does not restart the signalling (USBDwc2.h, RemoteWakeup()). The
	// contract says notReady only for a bus that is not suspended, which the bus still is during the signalling.
	static constexpr bool RefusesRepeatedWakeup = false;
	// The data toggle of the control pipe is kept by the core's control state machine, and RM0383 applies SD0PID and SD1PID to bulk and
	// interrupt endpoints only. The register does not show the DATA1 that a control IN stage starts with, so the check is not made here.
	static constexpr bool ControlToggleVisible = false;
};


int main() {
	return AdapterRules::Run<F4Fixture>("TestAdapterRulesF4");
}
