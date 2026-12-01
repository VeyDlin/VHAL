// expect: PurePursuit: AdaptiveLookahead needs a positive gain and a positive minimum
#include <Utilities/Math/Robotics/Path/PurePursuit.h>

using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>().AdaptiveLookahead(0.8f, 0.0f, 2.0f);
}>;

static_assert(sizeof(Follow) > 0);
