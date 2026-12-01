// expect: PurePursuit: the wheelbase must be positive
#include <Utilities/Math/Robotics/Path/PurePursuit.h>

using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>().Lookahead(0.5f).Wheelbase(-2.5f);
}>;

static_assert(sizeof(Follow) > 0);
