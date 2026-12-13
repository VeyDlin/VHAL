#include "SetFeatureRules.h"
#include "SimUSBDeviceAdapter.h"


int main() {
	return SetFeatureRules::Run<SimUsbDeviceAdapter>("TestSetFeatureRequest");
}
