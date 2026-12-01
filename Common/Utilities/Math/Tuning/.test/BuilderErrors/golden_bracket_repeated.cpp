// expect: GoldenSearch: give Bracket once
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A second bracket would replace the first, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Bracket(0.0f, 2.0f)
		.Tolerance(0.01f);
}>;

Rejected rejected;
