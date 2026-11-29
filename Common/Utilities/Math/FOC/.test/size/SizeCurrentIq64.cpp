#include <Utilities/Math/FOC/Loop.h>


// A typical current loop in IQ<24> with a sine table of 64 entries: two PI controllers and the two-shunt sensing.
using Current = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<
		PID::Controller<+[] { return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384); }>,
		PID::Controller<+[] { return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384); }>>()
		.SinePwm();
}>;


Current loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22)).SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21))).Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
