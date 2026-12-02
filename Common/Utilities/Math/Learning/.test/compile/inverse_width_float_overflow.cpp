// expect: Learning: the inverse width 1 / (2 s^2) does not fit the number type
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

// A width of 1e-20 passes the width check, but 2 s^2 is 2e-40 and 1 / (2 s^2) is 5e39, above the largest float.
using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Width(1.0e-20f);
}>;

Bad bad;
