// expect: StateSpace: choose a system with System(A, B, C, D)
#include <Utilities/Math/Control/StateSpace/StateSpace.h>


// A builder with no System has no sizes, so no block can be made from it.
using Rejected = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>();
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
