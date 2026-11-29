#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/FOC/Modules/Outer/Position.h>
#include <Utilities/Math/FOC/Modules/Outer/SpeedState.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <limits>


// Host checks for the position loop (Position, feeding SpeedLoop) with the CyclicInput form and the multi-turn count.
//
// The loops have the zero offset at the shaft angle of the test, so the electrical angle is zero there and the duty is the one of
// electrical angle zero: the duty of phase b is 0.5 + (sqrt3/2) vq.
//
// Bounds, fixed before the run.
// (P1) Short way across the turn. The shaft is at 0.05 and the reference is 0.95: the wrapped error is 0.95 - 0.05 - 1 = -0.1 turn
// (the error 0.9 is beyond half a turn, so it is taken once less a turn). The position controller is proportional, Kp = 2, so its
// output is -0.2 turns per second. The speed controller has a rate of 10 hertz and Kps = 10, so the speed reference is -0.2 / 10 =
// -0.02 turn per period, and the speed output (the iq reference, with zero speed) is 10 x -0.02 = -0.2. The current loop's q output
// with zero current is Kc (-0.2) = -0.1 for Kc = 0.5, and the duty of phase b is 0.5 - (sqrt3/2) 0.1 = 0.4133975. The mirror (the
// shaft at 0.95, the reference at 0.05) gives 0.5866025. The bound is 2e-5. The first tick only primes the speed measurement, so the
// duties are checked after the third tick.
// (P2) Multi-turn count (PositionState::Measure, the type the module holds, checked directly). The fractions 0.5, 0.8, 0.1, 0.4,
// 0.85, 0.2, 0.9, 0.2 give positions 0.5, 0.8, 1.1, 1.4, 1.85, 2.2, 1.9, 2.2, each step less than half a turn. The count limit is
// checked too: with a limit of 2, the overflow flag is set when the count reaches 2 and clears when it leaves it. The values are
// exact in float and in IQ<24> up to the rounding of the fraction to the number type, so the bound is 1e-6.
// (P3) Refusals (R1). With CyclicInput a reference of 1.5 is invalidParameter, NaN is invalidParameter (in IQ too, since the test is
// on the value given), and IQ 200 is outOfRange; each keeps the previous reference, so the duty of (P1) is unchanged: the bound is 2e-5.
namespace {


constexpr double sqrt3Half = 0.8660254037844386;
constexpr double dutyBound = 2e-5;
constexpr double stateBound = 1e-6;


// (P1): the short way across the turn, both directions, through the speed loop and the current loop.
template<typename T>
void ShortWayChecks(const char* name) {
	using Position = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(2.0f).CyclicInput(0.0f, 1.0f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(10.0f).FixedRate(10);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Down = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).Zero(0.05f).CurrentSense().template CurrentLoop<Current, Current>()
			.template SpeedLoop<Speed>(1).template Position<Position>(1).SinePwm();
	}>;
	using Up = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).Zero(0.95f).CurrentSense().template CurrentLoop<Current, Current>()
			.template SpeedLoop<Speed>(1).template Position<Position>(1).SinePwm();
	}>;

	Down loop;
	FOCCheck::Expect(loop.SetPositionReference(0.95f) == ResultStatus::ok, "SetPositionReference accepts 0.95 turn with CyclicInput", __LINE__);
	for (int tick = 0; tick < 3; ++tick) {
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.05)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	char label[160];
	std::snprintf(label, sizeof label, "short way: reference 0.95 from 0.05 drives phase b to 0.4134 %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - (0.5 - sqrt3Half * 0.1)), dutyBound, __LINE__);

	Up mirror;
	mirror.SetPositionReference(0.05f);
	for (int tick = 0; tick < 3; ++tick) {
		mirror.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.95)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	std::snprintf(label, sizeof label, "short way: reference 0.05 from 0.95 drives phase b to 0.5866 %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(mirror.Get().duty[1]) - (0.5 + sqrt3Half * 0.1)), dutyBound, __LINE__);
}


// (P2): the whole turns of a multi-turn position, counted from the wraps of the fraction; the count limit and its flag.
template<typename T>
void MultiTurnCountChecks(const char* name, double bound) {
	using Position = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(2.0f).FixedRate(1000);
	}>;

	const double fractions[8] = {0.5, 0.8, 0.1, 0.4, 0.85, 0.2, 0.9, 0.2};
	const double positions[8] = {0.5, 0.8, 1.1, 1.4, 1.85, 2.2, 1.9, 2.2};
	FOC::PositionState<T, Position> state;
	double worst = 0.0;
	for (int index = 0; index < 8; ++index) {
		state.Measure(FOCCheck::FromDouble<T>(fractions[index]), 1000);
		double position = static_cast<double>(state.count) + FOCCheck::ToDouble(state.fraction);
		double error = std::fabs(position - positions[index]);
		if (error > worst) {
			worst = error;
		}
	}
	char label[160];
	std::snprintf(label, sizeof label, "multi-turn position follows the wraps of the fraction %s", name);
	FOCCheck::Report(label, worst, bound, __LINE__);

	FOC::PositionState<T, Position> limited;
	limited.Measure(FOCCheck::FromDouble<T>(0.5), 2);
	bool clear = !limited.overflow && limited.count == 0;
	limited.Measure(FOCCheck::FromDouble<T>(0.8), 2);
	limited.Measure(FOCCheck::FromDouble<T>(0.1), 2);
	bool belowLimit = !limited.overflow && limited.count == 1;
	limited.Measure(FOCCheck::FromDouble<T>(0.4), 2);
	limited.Measure(FOCCheck::FromDouble<T>(0.85), 2);
	limited.Measure(FOCCheck::FromDouble<T>(0.2), 2);
	bool atLimit = limited.overflow && limited.count == 2;
	limited.Measure(FOCCheck::FromDouble<T>(0.9), 2);
	bool cleared = !limited.overflow && limited.count == 1;
	std::snprintf(label, sizeof label, "the count sets the overflow flag at the limit and clears it below %s", name);
	FOCCheck::Expect(clear && belowLimit && atLimit && cleared, label, __LINE__);
}


// (P3): the refusals of the reference keep the previous one.
template<typename T>
void ReferenceRefusalChecks(const char* name) {
	using Position = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(2.0f).CyclicInput(0.0f, 1.0f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(10.0f).FixedRate(10);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).Zero(0.05f).CurrentSense().template CurrentLoop<Current, Current>()
			.template SpeedLoop<Speed>(1).template Position<Position>(1).SinePwm();
	}>;

	Loop loop;
	loop.SetPositionReference(0.95f);
	FOCCheck::Expect(loop.SetPositionReference(1.5f) == ResultStatus::invalidParameter,
		"SetPositionReference refuses 1.5 turn with CyclicInput with invalidParameter", __LINE__);
	FOCCheck::Expect(loop.SetPositionReference(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter,
		"SetPositionReference refuses NaN with invalidParameter", __LINE__);
	if constexpr (IQType<T>) {
		FOCCheck::Expect(loop.SetPositionReference(200.0f) == ResultStatus::outOfRange,
			"SetPositionReference refuses 200 turns in IQ with outOfRange", __LINE__);
	}
	for (int tick = 0; tick < 3; ++tick) {
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.05)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	char label[160];
	std::snprintf(label, sizeof label, "refused references keep the reference 0.95 %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - (0.5 - sqrt3Half * 0.1)), dutyBound, __LINE__);
}


}


// (P4): an IQ<24> position count reaches its limit of 127 whole turns at the tick the shaft has moved 127.2 turns (0.4 turn per tick
// from zero: the 318th tick). The next tick gives the zero vector, because Finite reads the flag of the tick before: all duties 0.5,
// exactly. The tick before is not the zero vector (its duties are the controller's, far from 0.5).
void CountLimitChecks() {
	using T = IQ<24, 64>;
	using Position = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Servo = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).VoltageMode().SinePwm().template Position<Position>(1).template SpeedScale<Speed>(1);
	}>;

	Servo servo;
	servo.SetPositionReference(0.0f);
	bool normalBefore = false;
	bool zeroAfter = false;
	for (int tick = 0; tick <= 319; ++tick) {
		servo.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.4 * static_cast<double>(tick))).Resolve();
		bool allHalf = true;
		for (int phase = 0; phase < 3; ++phase) {
			if (FOCCheck::ToDouble(servo.Get().duty[phase]) != 0.5) {
				allHalf = false;
			}
		}
		if (tick == 318) {
			normalBefore = !allHalf;
		}
		if (tick == 319) {
			zeroAfter = allHalf;
		}
	}
	FOCCheck::Expect(normalBefore && zeroAfter, "an IQ position at its count limit gives the zero vector on the next tick", __LINE__);
}


int main() {
	CountLimitChecks();
	ShortWayChecks<float>("float");
	ShortWayChecks<IQ<24, 64>>("IQ24 table 64");
	MultiTurnCountChecks<float>("float", stateBound);
	MultiTurnCountChecks<IQ<24, 64>>("IQ24 table 64", stateBound);
	ReferenceRefusalChecks<float>("float");
	ReferenceRefusalChecks<IQ<24, 64>>("IQ24 table 64");
	return FOCCheck::Finish();
}
