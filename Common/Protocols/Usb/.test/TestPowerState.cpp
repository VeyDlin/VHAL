#include "PowerStateRules.h"
#include "SimUSBDeviceAdapter.h"


int main() {
	return PowerStateRules::Run<SimUsbDeviceAdapter>("TestPowerState");
}
