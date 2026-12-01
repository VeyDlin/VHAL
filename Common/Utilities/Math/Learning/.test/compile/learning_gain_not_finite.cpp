// expect: Learning: the learning gain is not finite
#include <Utilities/Math/Learning/RadialBasisNetwork.h>
#include <limits>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(std::numeric_limits<float>::quiet_NaN())
		.FixedRate(1000);
}>;

Bad bad;
