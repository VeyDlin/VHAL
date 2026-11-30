#include <Utilities/Math/FOC/Loop.h>


// The same current loop as SizeSensorlessFloat.cpp with an absolute sensor in place of the sensorless angle: the row without the observer.
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using Current = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense()
		.template CurrentLoop<CurrentPid, CurrentPid>().SpaceVector();
}>;


Current loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(static_cast<float>(step) * 0.001f).SetPhaseCurrents(0.25f, -0.1f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
