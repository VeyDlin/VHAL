// expect: StateSpace: choose the tick rate with FixedRate(hz)
#include <Utilities/Math/Control/StateSpace/StateSpace.h>


// A block without FixedRate has no tick rate, so the configuration is refused.
using Rejected = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<1, 1, float>{{0.9f}}, Matrix<1, 1, float>{{0.1f}}, Matrix<1, 1, float>{{1.0f}}, Matrix<1, 1, float>{{0.0f}});
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
