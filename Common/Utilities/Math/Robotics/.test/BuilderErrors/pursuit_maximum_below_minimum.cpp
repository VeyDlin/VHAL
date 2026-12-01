// expect: PurePursuit: the maximum lookahead must not be below the minimum
#include <Utilities/Math/Robotics/Path/PurePursuit.h>

using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>().AdaptiveLookahead(0.8f, 2.0f, 0.3f);
}>;

static_assert(sizeof(Follow) > 0);
