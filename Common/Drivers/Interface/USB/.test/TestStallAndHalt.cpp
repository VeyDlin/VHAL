#include "StallAndHaltRules.h"
#include "SimUSBDeviceAdapter.h"


int main() {
	return StallAndHaltRules::Run<SimUSBDeviceAdapter>("TestStallAndHalt");
}
