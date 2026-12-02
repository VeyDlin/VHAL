// expect: GoldenSearch: the tolerance must be below the bracket width
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A tolerance at or above the bracket width stops before the first decision, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(2.0f);
}>;

Rejected rejected;
