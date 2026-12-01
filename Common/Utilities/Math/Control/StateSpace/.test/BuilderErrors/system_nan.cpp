// expect: StateSpace: System matrices must be finite
#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <limits>


// A NaN element of A makes every output NaN from the first step, so the builder refuses it as the setters do.
using Rejected = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<1, 1, float>{{std::numeric_limits<float>::quiet_NaN()}}, Matrix<1, 1, float>{{0.1f}}, Matrix<1, 1, float>{{1.0f}},
			Matrix<1, 1, float>{{0.0f}})
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
