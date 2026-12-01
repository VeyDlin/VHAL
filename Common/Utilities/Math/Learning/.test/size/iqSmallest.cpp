#include <Utilities/Math/Learning/RadialBasisNetwork.h>


// The smallest IQ configuration: four centres on one axis, IQ24, the output, the weight setter and the weight bound that an IQ network
// needs.
using Rbf = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<IQ<24>>()
		.Centres(4, -1.0f, 1.0f)
		.WeightBound(1.0f);
}>;


Rbf rbf;


int SizeRun(int step) {
	rbf.SetWeight(static_cast<uint32>(step), 0.5f);
	rbf.Update(IQ<24>::FromFloat(static_cast<float>(step) * 0.25f - 0.5f));
	return static_cast<int>(static_cast<float>(rbf.Output()) * 1000.0f);
}
