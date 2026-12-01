// expect: GoldenSearch: give NoiseMargin once
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A second NoiseMargin would replace the first, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f)
		.NoiseMargin(0.001f)
		.NoiseMargin(0.002f);
}>;

Rejected rejected;
