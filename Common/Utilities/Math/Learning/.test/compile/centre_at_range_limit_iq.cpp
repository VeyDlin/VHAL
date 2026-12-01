// expect: Learning: a centre does not fit the number type
#include <Utilities/Math/Learning/RadialBasisNetwork.h>

// IQ<24> holds magnitudes below 128: a centre of 128 would saturate to 127.99999994 when it is converted.
using Bad = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(3, 0.0f, 128.0f)
		.WeightBound(1.0f);
}>;

Bad bad;
