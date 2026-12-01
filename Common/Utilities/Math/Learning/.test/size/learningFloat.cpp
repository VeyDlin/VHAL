#include <Utilities/Math/Learning/RadialBasisNetwork.h>


// The learning configuration: eight centres on one axis, float, the learning law at 1000 Hz, the weight bound and the freeze.
using Rbf = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<float>()
		.Centres(8, -1.0f, 1.0f)
		.Learning(0.5f)
		.FixedRate(1000)
		.WeightBound(4.0f)
		.Freezable();
}>;


Rbf rbf;


int SizeRun(int step) {
	rbf.SetFrozen(step == 2);
	rbf.Update(static_cast<float>(step) * 0.25f - 0.5f);
	rbf.Learn(0.25f + static_cast<float>(step));
	return static_cast<int>(rbf.Output() * 1000.0f);
}
