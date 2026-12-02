#include <Utilities/Math/Learning/RadialBasisNetwork.h>


// The largest configuration of the design: two axes of eight centres each, double, the learning law at 1000 Hz, the weight bound and
// the freeze. The sigma modification is deferred, so it is not in the configuration.
using Rbf = Learning::RadialBasisNetwork<+[] {
	return Learning::RadialBasisBuilder<double>()
		.Centres(8, 8, -1.0, 1.0, -1.0, 1.0)
		.Learning(0.5)
		.FixedRate(1000)
		.WeightBound(4.0)
		.Freezable();
}>;


Rbf rbf;


int SizeRun(int step) {
	const double x = static_cast<double>(step) * 0.25 - 0.5;
	rbf.SetFrozen(step == 2);
	rbf.Update(x, -x);
	rbf.Learn(0.25 + static_cast<double>(step));
	return static_cast<int>(rbf.Output() * 1000.0);
}
