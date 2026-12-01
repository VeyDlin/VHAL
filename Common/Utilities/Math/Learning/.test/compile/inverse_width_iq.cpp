// expect: Learning: the inverse width 1 / (2 s^2) does not fit the number type
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

// The spacing is 0.05, so 1 / (2 s^2) is 200, above the 128 of IQ<24>. The division would saturate silently, so the builder refuses it.
using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(9, -0.2f, 0.2f)
		.WeightBound(1.0f);
}>;

Bad bad;
