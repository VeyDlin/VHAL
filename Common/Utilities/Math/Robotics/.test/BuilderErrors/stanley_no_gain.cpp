// expect: Stanley: Gain is required
#include <Utilities/Math/Robotics/Path/Stanley.h>

using Lateral = Robotics::Stanley<+[] {
	return Robotics::StanleyBuilder<float>();
}>;

static_assert(sizeof(Lateral) > 0);
