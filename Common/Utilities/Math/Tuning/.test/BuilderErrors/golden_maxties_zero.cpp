// expect: GoldenSearch: MaxTies needs at least one tie
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A search that allows no tie would have no rule for an equal pair of points, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f)
		.MaxTies(0);
}>;

Rejected rejected;
