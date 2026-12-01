#include "ControlStageRules.h"
#include "SimUSBDeviceAdapter.h"


// The fixture of the simulator. The simulator is the adapter, so the scripted host is its own methods.
struct SimControlStageFixture {
	using Adapter = SimUSBDeviceAdapter;
	static constexpr bool ControlToggleVisible = true;
	// The simulator arms the new stage in the SETUP itself.
	static constexpr bool DefersStageArm = false;
};


int main() {
	return ControlStageRules::Run<SimControlStageFixture>("TestControlStages");
}
