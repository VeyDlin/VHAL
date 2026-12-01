// expect: DifferentialDrive: one of Midpoint and ExactArc is required
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>

using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.05).Track(0.30).Midpoint().ExactArc();
}>;

static_assert(sizeof(Odometry) > 0);
