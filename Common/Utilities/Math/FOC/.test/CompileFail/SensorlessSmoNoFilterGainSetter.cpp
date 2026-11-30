// expect: SetFilterGain
#include <Utilities/Math/FOC/Loop.h>


// The filter gain is a build-time value of the loop: the transfer table depends on it, so the loop has no run-time setter for it.
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().SensorlessSmo(FOC::SmoConfig{
		.sampleRate = 10000.0,
		.voltageBase = 1.0,
		.currentBase = 0.0129,
		.resistance = 2.0,
		.inductance = 0.2,
		.slidingGain = 0.5,
		.filterGain = 0.1,
		.errorLimit = 0.5,
		.fluxLinkage = 0.001,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = 1000.0,
		.minElectricalSpeed = 50.0
	}).CurrentSense().VoltageMode().SinePwm();
}>;

int main() {
	Drive loop;
	loop.SetFilterGain(0.5f);
	return 0;
}
