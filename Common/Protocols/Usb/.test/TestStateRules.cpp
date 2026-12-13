#include "StateRules.h"
#include "SimUSBDeviceAdapter.h"


int main() {
	return StateRules::Run<SimUsbDeviceAdapter>("TestStateRules");
}
