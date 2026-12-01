// expect: PurePursuit: one of Lookahead and AdaptiveLookahead is required
#include <Utilities/Math/Robotics/Path/PurePursuit.h>

using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>().Lookahead(0.5f).AdaptiveLookahead(0.8f, 0.3f, 2.0f);
}>;

static_assert(sizeof(Follow) > 0);
