#include "PowerStateRules.h"
#include "SimUsbDeviceAdapter.h"


int main() {
	return PowerStateRules::Run<SimUsbDeviceAdapter>("TestPowerState");
}
