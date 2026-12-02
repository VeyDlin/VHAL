// expect: Learning: FixedRate is given once
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000)
		.FixedRate(500);
}>;

Bad bad;
