#include "StallAndHaltRules.h"
#include "SimUsbDeviceAdapter.h"


int main() {
	return StallAndHaltRules::Run<SimUsbDeviceAdapter>("TestStallAndHalt");
}
