#include <Utilities/Math/FOC/Loop.h>


// A typical field-weakening loop in IQ<24> with a sine table of 64 entries: the current loop with the Mtpa option, and the field
// weakening, which needs the decoupling coefficients of the same motor (Ld 1 mH, Lq 2 mH, psi 10 mWb, 16 kHz, 24 V).
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using Field = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense()
		.template CurrentLoop<CurrentPid, CurrentPid>()
		.Decoupling(1e-3, 2e-3, 0.01, 16384.0, 24.0)
		.Mtpa(0.01, 1e-3, 2e-3)
		.FieldWeakening()
		.SinePwm();
}>;


Field loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22))
		.SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21)))
		.Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
