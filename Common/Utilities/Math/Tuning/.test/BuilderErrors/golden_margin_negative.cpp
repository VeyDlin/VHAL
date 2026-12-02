// expect: GoldenSearch: the noise margin must not be negative
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A tie is a difference within the margin; a negative margin has no meaning, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f)
		.NoiseMargin(-0.1f);
}>;

Rejected rejected;
