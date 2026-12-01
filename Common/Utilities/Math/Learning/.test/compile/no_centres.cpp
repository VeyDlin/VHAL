// expect: Learning: Centres is missing from the builder
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Width(0.5f);
}>;

Bad bad;
