// expect: Smith: Integrator needs FirstOrder
#include <Utilities/Math/Control/Smith/SmithBuilder.h>


// The integrator is in series with the first-order model, so it cannot be chosen alone.
constexpr auto Rejected =Control::SmithBuilder<float>()
	.MaxDelay(16)
	.Integrator();

int main() {
	(void)Rejected;
	return 0;
}
