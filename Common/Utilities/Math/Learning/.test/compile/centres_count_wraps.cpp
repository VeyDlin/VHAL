// expect: Learning: the number of centres does not fit a 32-bit index
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

// 65536 by 65536 centres is 2^32, which wraps to zero in the 32-bit count: the builder refuses it.
using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(65536, 65536, -1.0f, 1.0f, -1.0f, 1.0f);
}>;

Bad bad;
