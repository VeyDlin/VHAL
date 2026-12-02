// expect: GoldenSearch: the bracket low must be below the high
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A bracket with its low above its high holds no maximum, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(1.0f, 0.0f)
		.Tolerance(0.01f);
}>;

Rejected rejected;
