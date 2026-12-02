// expect: GoldenSearch: give MaxTies once
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A second MaxTies would replace the tie limit, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f)
		.MaxTies(2)
		.MaxTies(3);
}>;

Rejected rejected;
