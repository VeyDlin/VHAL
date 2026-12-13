#include "RoutingRules.h"
#include "SimUSBDeviceAdapter.h"


int main() {
	return RoutingRules::Run<SimUsbDeviceAdapter>("TestRouting");
}
