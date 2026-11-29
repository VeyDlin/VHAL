#include <Utilities/Math/FOC/Loop.h>


// The typical field-weakening loop of SizeFieldIq64.cpp without the FieldWeakening option: the current loop with Mtpa and decoupling,
// at the same motor and sample rate. The difference to the field-weakening row is the cost of FieldWeakening alone.
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using Mtpa = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense()
		.template CurrentLoop<CurrentPid, CurrentPid>()
		.Decoupling(1e-3, 2e-3, 0.01, 16384.0, 24.0)
		.Mtpa()
		.SinePwm();
}>;


constinit Mtpa loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22))
		.SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21)))
		.Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
