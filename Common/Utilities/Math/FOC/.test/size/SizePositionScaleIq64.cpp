#include <Utilities/Math/FOC/Loop.h>


// The smallest loop of the speed track: a position loop over a speed loop on the voltage path, in IQ<24> with the sine table of 64
// entries. The position is the single-turn form (CyclicInput); the two controllers are proportional. The speed controller's FixedRate
// is the loop rate divided by its period (4 ticks), by the rule of the SpeedLoop page.
using PositionPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(3.0f).CyclicInput(0.0f, 1.0f).FixedRate(1024);
}>;


using SpeedPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(10.0f).FixedRate(4096);
}>;


using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).VoltageMode().SinePwm()
		.template Position<PositionPid>(4)
		.template SpeedScale<SpeedPid>(4);
}>;


constinit Servo loop;


int SizeRun(int step) {
	loop.SetPositionReference(IQ<24, 64>::FromRaw(1 << 22));
	loop.SetMechanicalAngle(IQ<24, 64>::FromRaw(step << 22)).Resolve();
	return static_cast<int>(loop.Get().duty[1].raw);
}
