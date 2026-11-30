// expect: FOC: Zero needs AbsoluteSensor or ResolverAngle
#include <Utilities/Math/FOC/Loop.h>


using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().SensorlessSmo(FOC::SmoConfig{
		.sampleRate = 10000.0,
		.voltageBase = 24.0,
		.currentBase = 10.0,
		.resistance = 0.515,
		.inductance = 0.286e-3,
		.slidingGain = 0.5,
		.filterGain = 0.1,
		.errorLimit = 0.5,
		.fluxLinkage = 2.41e-3,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = 200.0,
		.minElectricalSpeed = 10.0
	}).CurrentSense().VoltageMode().Zero(0.25f).SinePwm();
}>;

Drive loop;
