#include <Utilities/Math/FOC/Loop.h>


// A handover from an open-loop start to the sensorless run source in float: the open loop ramps, the speed loop is held until the join,
// and the chain has CurrentSense, CurrentLoop, SpeedLoop and SpaceVector, with the observer of SizeSensorlessFloat.cpp.
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;


using SpeedPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.2f).Integral(0.5f).Tracking().FixedRate(500);
}>;


using Start = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().OpenLoop(20000).SensorlessSmo(FOC::SmoConfig{
		.sampleRate = 20000.0,
		.voltageBase = 24.0,
		.currentBase = 10.0,
		.resistance = 0.515,
		.inductance = 0.286e-3,
		.slidingGain = 0.5,
		.filterGain = 0.25,
		.errorLimit = 0.5,
		.fluxLinkage = 2.41e-3,
		.convergedFraction = 0.5,
		.speedRatio = 40,
		.topElectricalSpeed = 1000.0,
		.minElectricalSpeed = 50.0
	}).Handover(FOC::HandoverConfig{
		.startCurrent = 0.2,
		.acceleration = 400.0,
		.handoverSpeed = 20.0,
		.speedTolerance = 4.0,
		.measureRatio = 20,
		.agreeTicks = 5,
		.joinTicks = 200,
		.timeoutTicks = 3000
	}).CurrentSense().template CurrentLoop<CurrentPid, CurrentPid>().template SpeedLoop<SpeedPid>(40).SpaceVector();
}>;


constinit Start loop;


int SizeRun(int step) {
	loop.SetPhaseCurrents(static_cast<float>(step + 1) * 0.1f, -0.1f).Resolve();
	return static_cast<int>(loop.Get().duty[1] * 1000.0f);
}
