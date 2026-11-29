// expect: SetSpeedReference(double)
// one error
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>


// An IQ loop takes its speed reference as a float: a double is refused at the requires clause of the setter.
using Id = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.04f).Integral(67.0f).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f)
		.FixedRate(20000);
}>;

using Speed = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(1.2f).Integral(45.0f).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f)
		.FixedRate(500);
}>;

using Loop = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>()
		.AbsoluteSensor(8)
		.CurrentSense()
		.CurrentLoop<Id, Id>()
		.Decoupling(0.286e-3, 0.286e-3, 2.418e-3, 20000.0, 24.0)
		.SpeedLoop<Speed>(40)
		.SinePwm();
}>;

int main() {
	Loop loop;
	loop.SetSpeedReference(50.9);
	return 0;
}
