// expect: DifferentialDrive: Track is required
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>

using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.05).Midpoint();
}>;

static_assert(sizeof(Odometry) > 0);
