// expect: GoldenSearch: the tolerance must be positive
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A tolerance of zero never ends the search, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.0f);
}>;

Rejected rejected;
