// expect: Learning: a centre does not fit the number type
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0e300, 1.0e300);
}>;

Bad bad;
