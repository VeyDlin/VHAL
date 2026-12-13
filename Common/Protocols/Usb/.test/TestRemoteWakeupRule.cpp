#include "RemoteWakeupRules.h"
#include "SimUSBDeviceAdapter.h"


int main() {
	return RemoteWakeupRules::Run<SimUsbDeviceAdapter>("TestRemoteWakeupRule");
}
