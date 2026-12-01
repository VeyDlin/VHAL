// expect: Learning: the centres are not two or more
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(1, -1.0f, 1.0f);
}>;

Bad bad;
