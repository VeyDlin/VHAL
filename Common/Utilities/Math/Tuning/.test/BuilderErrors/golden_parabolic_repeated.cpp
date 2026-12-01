// expect: GoldenSearch: give Parabolic once
#include <Utilities/Math/Tuning/Extremum/Golden.h>


// The vertex module is a flag: naming it twice is refused, as the other builder calls are.
using Rejected = Tuning::GoldenSearch<+[] {
	return Tuning::GoldenSearchBuilder<float>()
		.Bracket(0.0f, 1.0f)
		.Tolerance(0.01f)
		.Parabolic()
		.Parabolic();
}>;

Rejected rejected;
