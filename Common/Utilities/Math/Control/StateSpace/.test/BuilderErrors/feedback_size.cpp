// expect: StateSpace: StateFeedback needs K of M by N
#include <Utilities/Math/Control/StateSpace/StateSpace.h>


// A one-input, two-state block takes K of 1 by 2. A K of 2 by 2 is refused at the builder.
using Rejected = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(Matrix<2, 2, float>{{1.0f, 0.0f, 0.0f, 1.0f}}, Matrix<2, 1, float>{{0.0f, 1.0f}}, Matrix<1, 2, float>{{1.0f, 0.0f}},
			Matrix<1, 1, float>{{0.0f}})
		.StateFeedback(Matrix<2, 2, float>{{1.0f, 0.0f, 0.0f, 1.0f}})
		.FixedRate(1000);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
