// expect: Learning: Width is given once
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Width(0.5f)
		.Width(0.25f);
}>;

Bad bad;
