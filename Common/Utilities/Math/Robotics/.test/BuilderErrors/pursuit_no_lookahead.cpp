// expect: PurePursuit: one of Lookahead and AdaptiveLookahead is required
#include <Utilities/Math/Robotics/Path/PurePursuit.h>

using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>().Wheelbase(2.5f);
}>;

static_assert(sizeof(Follow) > 0);
