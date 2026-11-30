// expect: FOC: Position needs AbsoluteSensor or ResolverAngle
#include <Utilities/Math/FOC/Loop.h>


using Pid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(1.0f).FixedRate(1024);
}>;

using Servo = FOC::Loop<+[] {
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
	}).CurrentSense().VoltageMode().SinePwm().template Position<Pid>(4);
}>;

Servo loop;
