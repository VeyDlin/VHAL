// expect: PurePursuit: the lookahead distance must be positive
#include <Utilities/Math/Robotics/Path/PurePursuit.h>

using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>().Lookahead(0.0f);
}>;

static_assert(sizeof(Follow) > 0);
