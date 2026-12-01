// expect: Learning: the weight bound is not finite
#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <limits>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.WeightBound(std::numeric_limits<float>::infinity());
}>;

Bad bad;
