// expect: Learning: the output bound N W does not fit the number type
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.WeightBound(1.0e38f);
}>;

Bad bad;
