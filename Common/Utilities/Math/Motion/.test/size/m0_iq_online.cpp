// IQ online trajectory, Cortex-M0+: the brake-then-move plan in float, the state in IQ<24>. The inputs are raw values of IQ<24>.
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Motion/OnlineTrajectory.h>


using Axis = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<IQ<24>>().Velocity(IQ<24>(2.0f)).Acceleration(IQ<24>(4.0f)).Jerk(IQ<24>(20.0f)).Retarget();
}>;


int32 SizeRunRaw(int32 targetRaw, int32 dtRaw) {
	Axis axis;
	axis.Reset(IQ<24>::FromRaw(0));
	axis.SetTarget(IQ<24>::FromRaw(targetRaw));
	axis.Step(IQ<24>::FromRaw(dtRaw));
	axis.SetTarget(IQ<24>::FromRaw(0));
	axis.Step(IQ<24>::FromRaw(dtRaw));
	return (axis.Position() + axis.Velocity() + axis.Acceleration()).raw;
}
