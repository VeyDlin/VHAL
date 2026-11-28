// IQ S-curve, Cortex-M0+: the seven-segment plan in float, the walk in IQ<24>. The inputs are raw values of IQ<24>.
#include <Utilities/DataTypes.h>
#include <Utilities/Math/Motion/SCurveProfile.h>


using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<IQ<24>>().Velocity(IQ<24>(2.0f)).Acceleration(IQ<24>(4.0f)).Jerk(IQ<24>(20.0f));
}>;


int32 SizeRunRaw(int32 targetRaw, int32 dtRaw) {
	Move move;
	move.Plan(IQ<24>::FromRaw(0), IQ<24>::FromRaw(targetRaw));
	while (!move.Done()) {
		move.Step(IQ<24>::FromRaw(dtRaw));
	}
	return (move.Position() + move.Velocity() + move.Acceleration()).raw;
}
