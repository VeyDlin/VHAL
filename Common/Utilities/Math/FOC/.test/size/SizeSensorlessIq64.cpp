#include <Utilities/Math/FOC/Loop.h>


// A sensorless current loop in IQ<24, 64>: the SensorlessSmo angle with the two-shunt sensing, two PI controllers and space vector modulation.
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using Current = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().SensorlessSmo(FOC::SmoConfig{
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
		.speedRatio = 40
	}).CurrentSense().template CurrentLoop<CurrentPid, CurrentPid>().SpaceVector();
}>;


// Not constinit: the observer's constants are computed at run time (exp and expm1), so the loop needs start-up code.
Current loop;


int SizeRun(int step) {
	loop.SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21)))
		.Resolve();
	return static_cast<int>(loop.Get().duty[1].raw) + step;
}
