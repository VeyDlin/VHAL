#include <VHAL.h>
#include <Drivers/Interface/USB/.test/ControlStageRules.h>
#include "ScriptedF4Adapter.h"


// The fixture of the F4 port: the scripted host of its DWC2 register model. The rules are the same as the simulator's.
struct F4ControlStageFixture {
	using Adapter = ScriptedF4Adapter;
	// The control pipe's data PID is kept by the core's control state machine: RM0090 applies DPID, SD0PID and SD1PID to bulk and
	// interrupt endpoints only, and no OTG_FS register shows the PID of a control packet. The toggle checks are not made on this port.
	static constexpr bool ControlToggleVisible = false;
};


int main() {
	return ControlStageRules::Run<F4ControlStageFixture>("TestControlStagesF4");
}
