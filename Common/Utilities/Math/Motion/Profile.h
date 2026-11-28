#pragma once
#include <Utilities/Math/Motion/OnlineTrajectory.h>
#include <Utilities/Math/Motion/ProfileBuilder.h>
#include <Utilities/Math/Motion/SCurveProfile.h>
#include <Utilities/Math/Motion/TrapezoidalProfile.h>
#include <type_traits>


namespace Motion {


// The class that a builder selects: Retarget gives the online trajectory, a Jerk gives the S-curve, and neither gives the trapezoid.
// Only the chosen class is instantiated, so the others add no code and no data to the image.
template<auto Make>
inline constexpr bool ProfileRetargets = Make().Retargets();


template<auto Make>
inline constexpr bool ProfileHasJerk = Make().HasJerk();


// The profile of a builder: Profile<+[] { return ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f); }> is a TrapezoidalProfile.
template<auto Make>
using Profile = std::conditional_t<
	ProfileRetargets<Make>,
	OnlineTrajectory<Make>,
	std::conditional_t<ProfileHasJerk<Make>, SCurveProfile<Make>, TrapezoidalProfile<Make>>>;


}
