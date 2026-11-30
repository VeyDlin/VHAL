// expect: SetFilterGain
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>


// An IQ loop takes the filter gain as a float: a double is refused at the requires clause of the setter.
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().SensorlessSmo(FOC::SmoConfig{
		.sampleRate = 10000.0,
		.voltageBase = 1.0,
		.currentBase = 0.0129,
		.resistance = 2.0,
		.inductance = 0.2,
		.slidingGain = 0.5,
		.filterGain = 0.1,
		.errorLimit = 0.5,
		.fluxLinkage = 0.001,
		.convergedFraction = 0.5,
		.speedRatio = 40
	}).CurrentSense().VoltageMode().SinePwm();
}>;

int main() {
	Drive loop;
	loop.SetFilterGain(0.5);
	return 0;
}
