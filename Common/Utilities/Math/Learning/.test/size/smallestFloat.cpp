#include <Utilities/Math/Learning/RadialBasisNetwork.h>


// The smallest configuration: four centres on one axis, float, the output and one weight setter.
using Rbf = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(4, -1.0f, 1.0f);
}>;


Rbf rbf;


int SizeRun(int step) {
	rbf.SetWeight(static_cast<uint32>(step), 0.5f + static_cast<float>(step));
	rbf.Update(static_cast<float>(step) * 0.25f - 0.5f);
	return static_cast<int>(rbf.Output() * 1000.0f);
}
