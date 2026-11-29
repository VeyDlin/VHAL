#include <Utilities/Math/FOC/Loop.h>


// The largest configuration so far: the current loop in IQ<24> with decoupling, the space vector modulator and the bus compensation.
using Largest = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<
		PID::Controller<+[] { return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384); }>,
		PID::Controller<+[] { return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384); }>>()
		.Decoupling(1e-3, 1e-3, 0.01, 16384.0, 24.0)
		.SpaceVector()
		.BusCompensation(24.0f);
}>;


Largest loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22)).SetPhaseCurrents(IQ<24, 64>::FromRaw(1 << 22), IQ<24, 64>::FromRaw(-(1 << 21))).SetBusVoltage(IQ<24, 64>::FromRaw(23 << 24));
	loop.Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
