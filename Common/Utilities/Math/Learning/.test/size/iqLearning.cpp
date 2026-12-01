#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Learning/RadialBasisNetwork.h>


// The learning configuration on IQ24: four centres on one axis, the learning law at 1000 Hz and the weight bound that an IQ network needs.
using Rbf = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(4, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000)
		.WeightBound(1.0f);
}>;


Rbf rbf;


int SizeRun(int step) {
	rbf.Update(IQ<24>::FromFloat(static_cast<float>(step) * 0.25f - 0.5f));
	rbf.Learn(IQ<24>::FromFloat(0.25f + static_cast<float>(step)));
	return static_cast<int>(static_cast<float>(rbf.Output()) * 1000.0f);
}
