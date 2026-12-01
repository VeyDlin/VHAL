// The relay tuner in double, the smallest configuration, Cortex-M4 with the single-precision FPU (double is soft-float on this part).
// The configurations of the wave use float, so this row is the cost of the double form when it is used. The probe runs the tuner on
// a square measurement until the run is done, and reads the result.
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


using Tuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<double>()
		.Relay(2.0, 0.5, 0.0)
		.Measure(3, 1)
		.Timeout(20000)
		.FixedRate(1000.0);
}>;


float SizeRun(float target, float dt) {
	Tuner tuner;
	double last = 0.0;
	for (uint32 tick = 0; tuner.State() == Tuning::RelayState::running && tick < 4096; ++tick) {
		double measurement = ((tick >> 3) & 1U) ? static_cast<double>(target) : -static_cast<double>(target);
		last = tuner.Step(measurement).command;
	}

	double gain = tuner.State() == Tuning::RelayState::done ? tuner.Result().gain : static_cast<double>(dt);
	return static_cast<float>(last + gain);
}
