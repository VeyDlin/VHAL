#include "RemoteWakeupRules.h"
#include "SimUsbDeviceAdapter.h"


int main() {
	return RemoteWakeupRules::Run<SimUsbDeviceAdapter>("TestRemoteWakeupRule");
}
