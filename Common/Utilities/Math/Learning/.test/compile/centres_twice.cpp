// expect: Learning: Centres is given once
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f)
		.Centres(4, -2.0f, 2.0f);
}>;

Bad bad;
