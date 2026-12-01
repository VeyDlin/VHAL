// expect: Learning: the high centre is not above the low centre
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, 1.0f, -1.0f);
}>;

Bad bad;
