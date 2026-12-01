// expect: GoldenSearch: give a Tolerance
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A search with no tolerance has no stopping width, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f);
}>;

Rejected rejected;
