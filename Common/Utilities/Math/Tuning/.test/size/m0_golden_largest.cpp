// The golden-section search with the noise margin, the tie count and the parabolic vertex, in single precision, Cortex-M0+ without an FPU
// (the arithmetic is soft float). The probe makes one request and one report, so the compiler keeps the run and the result.
#include <Utilities/Math/Tuning/Extremum/Golden.h>


using Search = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f)
		.NoiseMargin(0.002f)
		.MaxTies(4)
		.Parabolic();
}>;

float SizeRun(float target, float dt) {
	Search search;
	float probe = search.Request();
	for (uint32 index = 0; index < 64 && !search.Done(); index = index + 1) {
		search.Report(target * probe + dt);
		probe = search.Request();
	}
	return search.Best();
}
