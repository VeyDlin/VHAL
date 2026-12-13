#include <Utilities/Math/Foc/Loop.h>


// A sensorless current loop in float: the SensorlessSmo angle with the two-shunt sensing, two PI controllers and space vector modulation.
using CurrentPid = Pid::Controller<+[] {
	return Pid::Builder<float>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using Current = Foc::Loop<+[] {
	return Foc::LoopBuilder<float>().SensorlessSmo(Foc::SmoConfig{
		.sampleRate = 20000.0,
		.voltageBase = 24.0,
		.currentBase = 10.0,
		.resistance = 0.515,
		.inductance = 0.286e-3,
		.slidingGain = 0.5,
		.filterGain = 0.25,
		.errorLimit = 0.5,
		.fluxLinkage = 2.41e-3,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = 1000.0,
		.minElectricalSpeed = 50.0
	}).CurrentSense().template CurrentLoop<CurrentPid, CurrentPid>().SpaceVector();
}>;


constinit Current loop;


int SizeRun(int step) {
	loop.SetPhaseCurrents(static_cast<float>(step + 1) * 0.1f, -0.1f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
