// expect: Learning: the weight bound is not above zero
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.WeightBound(0.0f);
}>;

Bad bad;
