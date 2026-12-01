// expect: Learning: the learning step Ts gamma does not fit the number type
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

// The gain 1e6 at 1000 Hz is the step 1000, above the 128 of IQ<24>: the step is refused, though the gain is kept in the setup type.
using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(1.0e6f)
		.FixedRate(1000)
		.WeightBound(1.0f);
}>;

Bad bad;
