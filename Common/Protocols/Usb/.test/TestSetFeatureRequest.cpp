#include "SetFeatureRules.h"
#include "SimUsbDeviceAdapter.h"


int main() {
	return SetFeatureRules::Run<SimUsbDeviceAdapter>("TestSetFeatureRequest");
}
