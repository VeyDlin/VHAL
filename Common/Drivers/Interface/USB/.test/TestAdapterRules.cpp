#include "AdapterRules.h"
#include "SimUSBDeviceAdapter.h"


// The fixture of the simulator. The simulator is the adapter, so the scripted host is its own methods.
struct SimUsbFixture {
	using Adapter = SimUSBDeviceAdapter;
	static constexpr uint8 HardwareEndpointCount = SimUSBDeviceAdapter::HardwareEndpointCount;
	static constexpr bool ScriptsBusErrors = true;
	static constexpr bool SupportsIsochronous = true;
	static constexpr bool SupportsDoubleBuffer = true;
	static constexpr bool SharesNumberRegister = true;
	static constexpr bool HasHighestEndpointTable = true;
	static constexpr bool RefusesRepeatedWakeup = true;
	static constexpr bool ControlToggleVisible = true;
};


int main() {
	return AdapterRules::Run<SimUsbFixture>("TestAdapterRules");
}
