// expect: SetVoltageLimit(double)
// one error
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>


// An IQ loop takes its run-time voltage limit as a float (IQ.h: no double on an IQ run-time path). The double call is refused at the
// requires clause of the setter.
using Id = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.04f).Integral(67.0f).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f)
		.FixedRate(20000);
}>;

using Field = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>()
		.AbsoluteSensor(8)
		.CurrentSense()
		.CurrentLoop<Id, Id>()
		.Decoupling(0.286e-3, 0.286e-3, 2.418e-3, 20000.0, 24.0)
		.FieldWeakening()
		.SinePwm();
}>;

int main() {
	Field loop;
	loop.SetVoltageLimit(0.4);
	return 0;
}
