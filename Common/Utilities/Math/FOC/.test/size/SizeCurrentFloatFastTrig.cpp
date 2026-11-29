#include <Utilities/Math/FOC/Loop.h>


// A typical current loop in float with the FastTrig option: two PI controllers and the two-shunt sensing.
using Current = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).FastTrig().CurrentSense().template CurrentLoop<
		PID::Controller<+[] { return PID::Builder<float>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384); }>,
		PID::Controller<+[] { return PID::Builder<float>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384); }>>()
		.SinePwm();
}>;


Current loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(static_cast<float>(step) * 0.001f).SetPhaseCurrents(0.25f, -0.1f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
