// expect: DifferentialDrive: WheelRadius is required
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>

using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().Track(0.30).Midpoint();
}>;

static_assert(sizeof(Odometry) > 0);
