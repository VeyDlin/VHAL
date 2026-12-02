// expect: GoldenSearch: the bracket must be finite
#include <Utilities/Math/Tuning/Extremum/Golden.h>
#include <limits>


// A bracket with an infinite end has no interval to narrow, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, std::numeric_limits<float>::infinity())
		.Tolerance(0.01f);
}>;

Rejected rejected;
