#include "StateRules.h"
#include "SimUSBDeviceAdapter.h"


int main() {
	return StateRules::Run<SimUSBDeviceAdapter>("TestStateRules");
}
