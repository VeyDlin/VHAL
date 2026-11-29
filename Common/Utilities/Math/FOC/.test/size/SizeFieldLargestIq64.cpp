#include <Utilities/Math/FOC/Loop.h>


// The largest configuration so far (the position over speed over current loop in IQ<24>, with the decoupling, the space vector
// modulator and the bus compensation), with the Mtpa option and the field weakening added. The Mtpa constants come from the decoupling
// coefficients of the same motor (Ld 1 mH, Lq 2 mH, psi 10 mWb).
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using SpeedPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(10.0f).Integral(20.0f).OutputLimits(-0.2f, 0.2f).FixedRate(4096);
}>;


using PositionPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(3.0f).Integral(0.2f).CyclicInput(0.0f, 1.0f).OutputLimits(-0.5f, 0.5f)
		.IntegratorLimits(-0.5f, 0.5f).FixedRate(1024);
}>;


using Largest = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).Zero(0.1f).CurrentSense()
		.template CurrentLoop<CurrentPid, CurrentPid>()
		.Decoupling(1e-3, 2e-3, 0.01, 16384.0, 24.0)
		.Mtpa()
		.FieldWeakening()
		.template SpeedLoop<SpeedPid>(4)
		.template Position<PositionPid>(4)
		.SpaceVector()
		.BusCompensation(24.0f);
}>;


constinit Largest loop;


int SizeRun(int step) {
	loop.SetPositionReference(IQ<24, 64>::FromRaw(1 << 23));
	loop.SetSpeedReference(IQ<24, 64>::FromRaw(1 << 22));
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22))
		.SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21)))
		.SetBusVoltage(IQ<24, 64>::FromRaw(23 << 24));
	loop.Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
