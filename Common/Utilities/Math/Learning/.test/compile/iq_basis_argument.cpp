// expect: Learning: the basis argument does not fit the number type
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

// The span of the grid is 12, and its square 144 is above the 128 of IQ<24>, so the distance cannot be formed. The inverse 1 / 72 fits.
using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(3, -6.0f, 6.0f)
		.WeightBound(1.0f);
}>;

Bad bad;
