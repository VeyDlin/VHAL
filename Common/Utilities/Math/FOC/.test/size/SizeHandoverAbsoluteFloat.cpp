#include <Utilities/Math/FOC/Loop.h>


// A handover from an open-loop start to an absolute sensor in float: the same current loop as SizeAbsoluteSpaceVectorFloat.cpp, with the
// open loop as the start source and the handover joining the two angles.
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using Start = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(20000).AbsoluteSensor(4)
		.Handover(FOC::HandoverConfig{
			.startCurrent = 0.2,
			.acceleration = 400.0,
			.handoverSpeed = 20.0,
			.speedTolerance = 4.0,
			.measureRatio = 20,
			.agreeTicks = 5,
			.joinTicks = 200,
			.timeoutTicks = 3000
		})
		.CurrentSense().template CurrentLoop<CurrentPid, CurrentPid>().SpaceVector();
}>;


constinit Start loop;


int SizeRun(int step) {
	loop.SetMechanicalAngle(static_cast<float>(step) * 0.001f).SetPhaseCurrents(0.25f, -0.1f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
