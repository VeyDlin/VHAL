// The relay tuner, the largest configuration (relay with two settled cycles and five averaged, float), Cortex-M4 with the
// single-precision FPU. The probe runs the tuner on a square measurement until the run is done, and reads the result. The measurement
// depends on the inputs, so the compiler keeps the run and the result.
#include <Utilities/Math/Tuning/Relay/RelayTuner.h>


using Tuner = Tuning::RelayTuner<+[] {
	return Tuning::RelayTunerBuilder<float>()
		.Relay(2.0f, 0.5f, 0.0f)
		.Measure(5, 2)
		.Timeout(40000)
		.FixedRate(1000.0f);
}>;


float SizeRun(float target, float dt) {
	Tuner tuner;
	float last = 0.0f;
	for (uint32 tick = 0; tuner.State() == Tuning::RelayState::running && tick < 4096; ++tick) {
		float measurement = ((tick >> 3) & 1U) ? target : -target;
		last = tuner.Step(measurement).command;
	}

	float gain = tuner.State() == Tuning::RelayState::done ? tuner.Result().gain : dt;
	return last + gain;
}
