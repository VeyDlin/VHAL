#include <Utilities/Math/FOC/Loop.h>


// A typical speed loop in IQ<24> with a sine table of 64 entries: the speed PI over the current loop of two PI controllers, with the
// two-shunt sensing. The speed period is four ticks.
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using SpeedPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(10.0f).Integral(20.0f).OutputLimits(-0.2f, 0.2f).FixedRate(4096);
}>;


using Speed = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense()
		.template CurrentLoop<CurrentPid, CurrentPid>()
		.template SpeedLoop<SpeedPid>(4)
		.SinePwm();
}>;


constinit Speed loop;


int SizeRun(int step) {
	loop.SetSpeedReference(IQ<24, 64>::FromRaw(1 << 22));
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22))
		.SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21)))
		.Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
