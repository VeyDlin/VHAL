#include "AdapterRules.h"
#include "SimUSBDeviceAdapter.h"


// The fixture of the simulator. The simulator is the adapter, so the scripted host is its own methods.
struct SimUsbFixture {
	using Adapter = SimUSBDeviceAdapter;
	static constexpr uint8 HardwareEndpointCount = SimUSBDeviceAdapter::HardwareEndpointCount;
};


int main() {
	return AdapterRules::Run<SimUsbFixture>("TestAdapterRules");
}
