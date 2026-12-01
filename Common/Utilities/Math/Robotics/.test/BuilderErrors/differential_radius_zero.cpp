// expect: DifferentialDrive: the wheel radius must be positive
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>

using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.0).Track(0.30).Midpoint();
}>;

static_assert(sizeof(Odometry) > 0);
