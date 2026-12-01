// expect: Learning: the basis argument does not fit the number type
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

// Each centre fits the float, but the span is 6e38 and its square is above the largest float, so the argument d^2 cannot be formed.
using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(2, -3.0e38f, 3.0e38f);
}>;

Bad bad;
