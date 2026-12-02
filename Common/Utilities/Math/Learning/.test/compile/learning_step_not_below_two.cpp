// expect: Learning: the learning step Ts gamma N is not below 2
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(2000.0f)
		.FixedRate(1000);
}>;

Bad bad;
