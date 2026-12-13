#include "StateRules.h"
#include "SimUsbDeviceAdapter.h"


int main() {
	return StateRules::Run<SimUsbDeviceAdapter>("TestStateRules");
}
