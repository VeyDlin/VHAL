// expect: at least one section
#include <Utilities/Math/Filter/BiquadCascade.h>


// A cascade with no section is refused.
using Rejected = FixedBiquadCascade<+[] {
	return CascadeDesign<float>();
}>;
Rejected rejectedCascade;
