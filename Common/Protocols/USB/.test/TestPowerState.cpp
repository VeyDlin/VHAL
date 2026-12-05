#include "PowerStateRules.h"
#include "SimUSBDeviceAdapter.h"


int main() {
	return PowerStateRules::Run<SimUSBDeviceAdapter>("TestPowerState");
}
