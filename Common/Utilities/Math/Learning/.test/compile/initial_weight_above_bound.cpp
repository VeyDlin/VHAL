// expect: Learning: the initial weight is above the weight bound
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Weights(2.0f)
		.WeightBound(1.0f);
}>;

Bad bad;
