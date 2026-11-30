// expect: FOC: Handover needs CurrentLoop
#include <Utilities/Math/FOC/Loop.h>


// The start holds the current references, so the handover needs the current torque path: a voltage loop has no references to hold.
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(20000).AbsoluteSensor(4)
		.Handover(FOC::HandoverConfig{.startCurrent = 0.2, .acceleration = 400.0, .handoverSpeed = 20.0, .speedTolerance = 4.0,
			.measureRatio = 20, .agreeTicks = 5, .joinTicks = 200, .timeoutTicks = 3000})
		.CurrentSense().VoltageMode().SinePwm();
}>;

Drive loop;
