// expect: GoldenSearch: give Tolerance once
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// A second tolerance would replace the first without a word, so the configuration is refused.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f)
		.Tolerance(0.02f);
}>;

Rejected rejected;
