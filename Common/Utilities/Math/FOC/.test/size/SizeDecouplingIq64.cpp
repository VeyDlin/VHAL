#include <Utilities/Math/FOC/Loop.h>


// The typical current loop of SizeCurrentIq64.cpp with the Decoupling option (the motor of SizeFieldIq64.cpp), and no Mtpa or field
// weakening. It isolates the cost of the Decoupling option in the field-weakening rows.
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using Coupled = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense()
		.template CurrentLoop<CurrentPid, CurrentPid>()
		.Decoupling(1e-3, 2e-3, 0.01, 16384.0, 24.0)
		.SinePwm();
}>;


constinit Coupled loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22))
		.SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21)))
		.Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
