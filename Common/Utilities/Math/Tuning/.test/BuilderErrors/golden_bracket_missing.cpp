// expect: GoldenSearch: give a Bracket
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A search without a bracket has no interval to narrow, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Tolerance(0.01f);
}>;

Rejected rejected;
