#include <Utilities/Math/FOC/Loop.h>


// The smallest loop with the Mtpa option in IQ<24> with a sine table of 64 entries: the current loop with its two PI controllers, the
// two-shunt current sensing, and Mtpa given its constants in the call (no Decoupling).
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using Smallest = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<CurrentPid, CurrentPid>()
		.Mtpa(0.01, 1e-3, 2e-3).SinePwm();
}>;


constinit Smallest loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22))
		.SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21)))
		.Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
