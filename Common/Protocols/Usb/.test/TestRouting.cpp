#include "RoutingRules.h"
#include "SimUsbDeviceAdapter.h"


int main() {
	return RoutingRules::Run<SimUsbDeviceAdapter>("TestRouting");
}
