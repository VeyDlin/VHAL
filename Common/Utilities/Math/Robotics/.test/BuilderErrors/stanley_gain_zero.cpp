// expect: Stanley: the gain must be positive
#include <Utilities/Math/Robotics/Path/Stanley.h>

using Lateral = Robotics::Stanley<+[] {
	return Robotics::StanleyBuilder<float>().Gain(0.0f);
}>;

static_assert(sizeof(Lateral) > 0);
