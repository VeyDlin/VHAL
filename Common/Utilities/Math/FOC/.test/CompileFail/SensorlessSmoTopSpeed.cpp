// expect: FOC: SensorlessSmo's top electrical speed must be positive and below half the sample rate
#include <Utilities/Math/FOC/Loop.h>


// The top speed of the transfer table is 6000 turns per second at a sample rate of 10 kHz: above the half rate, so it is refused.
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
		.topElectricalSpeed = 6000.0,
		.minElectricalSpeed = 50.0
	}).CurrentSense().VoltageMode().SinePwm();
}>;

Drive loop;
