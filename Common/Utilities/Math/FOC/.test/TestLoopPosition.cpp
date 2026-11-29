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
#include <numbers>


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
// (P3) Refusals. With CyclicInput a reference of 1.5 is invalidParameter, NaN is invalidParameter (in IQ too, since the test is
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
			// Derived before the run. At tick 318 the shaft is at 127.2 turns: count 127, fraction 0.2, so theta = 0.2 turn. The count
			// reaches its limit on this tick, and the position controller does not run on it (the overflow return of Step): its reference
			// is the one of tick 317, where the shaft was at 126.8 turns (count 126), error -126.8, output 0.5 x -126.8 = -63.4 turns per
			// second, a speed reference of -63.4 / 1000 = -0.0634 turn per period. The speed measured in the period is 0.4 turn (the change
			// of this tick, wrapped), so the SpeedScale output, the voltage vq, is -0.0634 - 0.4 = -0.4634. SinePwm at (vd, vq) = (0, vq):
			// alpha = -vq sin(2 pi 0.2), beta = vq cos(2 pi 0.2), and the duties are 0.5 + alpha, 0.5 - alpha / 2 + (sqrt3/2) beta,
			// 0.5 - alpha / 2 - (sqrt3/2) beta. Derived bound 5e-7, in four parts. (1) The shaft's 127.2 rounds to the IQ<24> LSB, so theta is
			// off by at most 3e-8 turn (1.9e-7 rad); with |vq| = 0.4634 the duties move by 0.4634 x 1.9e-7 x 1.37 = 1.2e-7 (1.37 is
			// |1/2| + |sqrt3/2| for the phases b and c). (2) The 64-entry table sine and cosine are within one LSB, 5.96e-8, at Q24 (the
			// IQMath wiki): 0.4634 x 5.96e-8 x 1.37 = 3.8e-8. (3) The speed reference is truncated to one LSB, and the measured speed is
			// off by two half-LSB roundings of the shaft (6e-8): vq is off by 1.2e-7, and the duties by 1.37 x 1.2e-7 = 1.6e-7. (4) About four
			// products and sums round by a half LSB each (3e-8): 1.2e-7. In all 4.4e-7, below 5e-7.
			const double vq = -0.0634 - 0.4;
			const double theta = 2.0 * std::numbers::pi * 0.2;
			const double alpha = -vq * std::sin(theta);
			const double beta = vq * std::cos(theta);
			const double expected[3] = {0.5 + alpha, 0.5 - alpha / 2.0 + sqrt3Half * beta, 0.5 - alpha / 2.0 - sqrt3Half * beta};
			double worst = 0.0;
			for (int phase = 0; phase < 3; ++phase) {
				double error = std::fabs(FOCCheck::ToDouble(servo.Get().duty[phase]) - expected[phase]);
				if (error > worst) {
					worst = error;
				}
			}
			FOCCheck::Report("the duties at tick 318, before the count limit, are the derived values", worst, 5e-7, __LINE__);
		}
		if (tick == 319) {
			zeroAfter = allHalf;
		}
	}
	FOCCheck::Expect(normalBefore && zeroAfter, "an IQ position at its count limit gives the zero vector on the next tick", __LINE__);
}


// (U) Units. The position output is mechanical turns per second, the speed reference is electrical: with four pole pairs, a
// position output of 0.1 turn per second is 0.4 electrical turns per second. The shaft is still at zero, the reference is 0.1 turn
// (cyclic), P = 1 for the position, the speed controller (1000 Hz, P = 1) and the current controller (P = 1, 1000 Hz). The speed
// reference per period is 0.4 / 1000 = 4e-4, the speed output (the iq reference, zero speed) is 4e-4, and the current loop's q output
// is 4e-4 (Kc = 1, zero current). At electrical angle zero the duty of phase b is 0.5 + (sqrt3/2) 4e-4 = 0.5003464. Without the pole
// pairs the duty would be 0.5 + (sqrt3/2) 1e-4 = 0.5000866, 2.6e-4 away. Bound 3e-7: each of the four quantities is rounded once or
// truncated (the division by 1000 truncates to the raw LSB, 6e-8) and the duty gains at most 0.87 of an error, so the error is below 2e-7.
template<typename T>
void UnitChecks(const char* name) {
	using Position = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).CyclicInput(0.0f, 1.0f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Current, Current>()
			.template SpeedLoop<Speed>(1).template Position<Position>(1).SinePwm();
	}>;

	Loop loop;
	loop.SetPositionReference(0.1f);
	for (int tick = 0; tick < 4; ++tick) {
		loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	char label[160];
	std::snprintf(label, sizeof label, "the position output in mechanical turns is multiplied by the pole pairs (duty of phase b) %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - (0.5 + sqrt3Half * 4e-4)), 3e-7, __LINE__);
	FOCCheck::Expect(loop.SpeedReferenceStatus() == ResultStatus::ok, "the speed reference of the units check is accepted", __LINE__);
}


// (S) A speed reference that the position refuses is readable: the error is 0.45 turn (cyclic, no wrap), P = 100 gives 45 mechanical
// turns per second, and with four pole pairs and a speed rate of 1 the reference per period is 180, beyond the 128 of iq24, so it is
// outOfRange and not written. The duty is then the duty of a zero speed reference (0.5), and the status reads outOfRange. Only an IQ
// refuses this way. The bound of the duty is 1e-6.
void RefusedStatusChecks() {
	using T = IQ<24, 64>;
	using Position = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(100.0f).CyclicInput(0.0f, 1.0f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Current, Current>()
			.template SpeedLoop<Speed>(1).template Position<Position>(1).SinePwm();
	}>;

	Loop loop;
	loop.SetPositionReference(0.45f);
	for (int tick = 0; tick < 3; ++tick) {
		loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	FOCCheck::Expect(loop.SpeedReferenceStatus() == ResultStatus::outOfRange,
		"a position speed reference beyond the range is refused and reads outOfRange", __LINE__);
	FOCCheck::Report("a refused position speed reference keeps the speed reference at zero (duty of phase b 0.5)",
		std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - 0.5), 1e-6, __LINE__);
}


// (M) Multi-turn position in float. The shaft starts at 0.5 turn and moves forward by 0.25 per tick to 1.5 turns, so the count goes to
// one at the wrap at 1.0. The reference is 0.5 turn, P = 0.5 for the position, so the error at rest is 0.5 - 1.5 = -1.0 and the output
// -0.5 turn per second. The speed controller (1000 Hz, P = 1, no speed at rest) gives the voltage -0.5 / 1000 = -5e-4. At rest theta is
// 0.5 turn: alpha = -vq sin(pi) = 0, beta = vq cos(pi) = 5e-4, so the duty of phase b is 0.5 + (sqrt3/2) 5e-4 = 0.5004330 and phase a
// is 0.5. The bound is 1e-6: the float rounding of these values is below 1e-7.
void MultiTurnFloatChecks() {
	using Position = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(1).VoltageMode().SinePwm().template Position<Position>(1).template SpeedScale<Speed>(1);
	}>;

	Loop loop;
	loop.SetPositionReference(0.5f);
	const float path[5] = {0.5f, 0.75f, 1.0f, 1.25f, 1.5f};
	for (float turns : path) {
		loop.SetMechanicalAngle(turns).Resolve();
	}
	loop.SetMechanicalAngle(1.5f).Resolve();
	char label[160];
	std::snprintf(label, sizeof label, "multi-turn position in float: the count follows the wrap at 1.0, duty of phase b %s", "float");
	FOCCheck::Report(label, std::fabs(static_cast<double>(loop.Get().duty[1]) - (0.5 + sqrt3Half * 5e-4)), 1e-6, __LINE__);
	FOCCheck::Report("multi-turn position in float: duty of phase a is 0.5 at rest", std::fabs(static_cast<double>(loop.Get().duty[0]) - 0.5),
		1e-6, __LINE__);
}


// (C) SpeedScale under a cyclic Position: the shaft is at 0.05 and the reference is 0.95, the short way is -0.1 turn, P = 2 gives
// -0.2 turn per second; the speed controller (rate 10 Hz, P = 10) gives vq = 10 x (-0.2 / 10) = -0.2. The zero offset is the shaft's
// 0.05, so theta is zero, and the duty of phase b is 0.5 - (sqrt3/2) 0.2 = 0.3267949. The bound is 2e-5.
void ScaleUnderCyclicChecks() {
	using T = IQ<24, 64>;
	using Position = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(2.0f).CyclicInput(0.0f, 1.0f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(10.0f).FixedRate(10);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).Zero(0.05f).VoltageMode().SinePwm()
			.template Position<Position>(1).template SpeedScale<Speed>(1);
	}>;

	Loop loop;
	loop.SetPositionReference(0.95f);
	for (int tick = 0; tick < 3; ++tick) {
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.05)).Resolve();
	}
	char label[160];
	std::snprintf(label, sizeof label, "SpeedScale under a cyclic Position takes the short way: duty of phase b %s", "IQ24 table 64");
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - (0.5 - sqrt3Half * 0.2)), 2e-5, __LINE__);
}


// (B) The position error beyond 128 turns. The reference is 100 turns and the shaft is at -50.2 turns: count -51, fraction 0.8, so the
// error is 100 - (-50.2) = 150.2, beyond the range of iq24 though both operands are in range. The position is proportional, P = 0.5
// (its output, 75.1 turns per second, is in range), so with one pole pair and the speed controller at 1000 Hz (P = 1) the reference per
// period is 0.0751, and the speed is zero at rest, so vq = 0.0751. The shaft moves 0.4 turn per tick backward for 125 ticks (to -50.0),
// then 0.2 turn (to -50.2), then holds one tick, so the speed is zero on the last tick. theta is 0.8 turn: the duty of phase c is
// 0.5 - alpha / 2 - (sqrt3/2) beta with alpha = -vq sin(2 pi 0.8), beta = vq cos(2 pi 0.8). A difference saturated to the range would
// give an error of 127.99 and vq = 0.0640, 0.011 away in the duty. The bound is 1e-5: a few roundings of an IQ<24> LSB.
template<typename T>
void BeyondRangeChecks(const char* name) {
	using Position = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>()
			.template SpeedLoop<Speed>(1).template Position<Position>(1).SinePwm();
	}>;

	Loop loop;
	loop.SetPositionReference(100.0f);
	// The first tick sets the start of the count (the power-on angle, zero here); the shaft is then followed from zero.
	loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	for (int step = 1; step <= 125; ++step) {
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(-0.4 * static_cast<double>(step))).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(-50.2)).SetPhaseCurrents(T(0), T(0)).Resolve();
	loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(-50.2)).SetPhaseCurrents(T(0), T(0)).Resolve();

	const double vq = 0.0751;
	const double theta = 2.0 * std::numbers::pi * 0.8;
	const double alpha = -vq * std::sin(theta);
	const double beta = vq * std::cos(theta);
	const double expected = 0.5 - alpha / 2.0 - sqrt3Half * beta;
	char label[160];
	std::snprintf(label, sizeof label, "the position error beyond 128 turns is not saturated (duty of phase c) %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[2]) - expected), 1e-5, __LINE__);
}


// (O) A float speed reference that overflows: P = 1e38, the error is 1 turn and there are four pole pairs, so the electrical product is
// 4e38, beyond FLT_MAX. It is outOfRange (an infinite product of finite operands), not invalidParameter, and the previous reference is
// kept. Before it the error is 1e-35 turn: the output is 1e38 x 1e-35 = 1e3 turns per second, the speed reference is 4e3 / 1000 = 4
// turns per period, the speed output is 1e-3 x 4 = 4e-3, and the current loop (Kc = 1) gives vq = 4e-3: the duty of phase b is
// 0.5 + (sqrt3/2) 4e-3 = 0.5034641. Bound 1e-7: the duty near 0.5 rounds by at most half an ulp (2^-25 = 3e-8), and the products near
// 4e-3 add less than 1e-9. After the refusal the status is outOfRange and the duty is unchanged; after a good period it is ok again, and
// Reset leaves it ok.
void FloatSpeedOverflowChecks() {
	using Position = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(1e38f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(1e-3f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Current, Current>()
			.template SpeedLoop<Speed>(1).template Position<Position>(1).SinePwm();
	}>;

	const double bound = 1e-7;
	const double expected = 0.5 + sqrt3Half * 4e-3;
	Loop loop;
	FOCCheck::Expect(loop.SetPositionReference(1e-35f) == ResultStatus::ok, "SetPositionReference accepts 1e-35 turn (float)", __LINE__);
	for (int tick = 0; tick < 4; ++tick) {
		loop.SetMechanicalAngle(0.0f).SetPhaseCurrents(0.0f, 0.0f).Resolve();
	}
	FOCCheck::Expect(loop.SpeedReferenceStatus() == ResultStatus::ok, "a float speed reference in range reads ok", __LINE__);
	FOCCheck::Report("a float speed reference in range is written (duty of phase b 0.5034641)",
		std::fabs(static_cast<double>(loop.Get().duty[1]) - expected), bound, __LINE__);

	FOCCheck::Expect(loop.SetPositionReference(1.0f) == ResultStatus::ok, "SetPositionReference accepts 1 turn (float)", __LINE__);
	loop.SetMechanicalAngle(0.0f).SetPhaseCurrents(0.0f, 0.0f).Resolve();
	FOCCheck::Expect(loop.SpeedReferenceStatus() == ResultStatus::outOfRange,
		"a float speed reference beyond the range (4e38 electrical) reads outOfRange, not invalidParameter", __LINE__);
	FOCCheck::Report("a refused float speed reference keeps the previous one (duty of phase b unchanged)",
		std::fabs(static_cast<double>(loop.Get().duty[1]) - expected), bound, __LINE__);

	FOCCheck::Expect(loop.SetPositionReference(1e-35f) == ResultStatus::ok, "SetPositionReference accepts 1e-35 turn again (float)", __LINE__);
	loop.SetMechanicalAngle(0.0f).SetPhaseCurrents(0.0f, 0.0f).Resolve();
	FOCCheck::Expect(loop.SpeedReferenceStatus() == ResultStatus::ok, "the status returns to ok after a good period (float)", __LINE__);

	FOCCheck::Expect(loop.SetPositionReference(1.0f) == ResultStatus::ok, "SetPositionReference accepts 1 turn before Reset (float)", __LINE__);
	loop.SetMechanicalAngle(0.0f).SetPhaseCurrents(0.0f, 0.0f).Resolve();
	FOCCheck::Expect(loop.SpeedReferenceStatus() == ResultStatus::outOfRange, "the refusal reads outOfRange before Reset (float)", __LINE__);
	loop.Reset();
	FOCCheck::Expect(loop.SpeedReferenceStatus() == ResultStatus::ok, "Reset returns the status to ok (float)", __LINE__);
}


// (N) The count overflow of an IQ<24> position reads outOfRange on the tick that reaches the limit (count 127), skips the period and
// does not refresh the speed reference. The shaft is followed as in (P4): tick k is at 0.4 k turns. Tick 317 is at 126.8 turns (count
// 126, status ok); tick 318 is at 127.2 turns (count 127, the limit: outOfRange). The loop then stops (Resolve gives the zero vector
// without running the modules, so the shaft is not measured again), and the status holds at 126.8 until Reset; Reset returns it to ok,
// and a period after Reset is ok. The checks are exact status values, so there is no bound.
void CountOverflowStatusChecks() {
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
	for (int tick = 0; tick < 318; ++tick) {
		servo.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.4 * static_cast<double>(tick))).Resolve();
	}
	FOCCheck::Expect(servo.SpeedReferenceStatus() == ResultStatus::ok, "the status is ok below the count limit", __LINE__);
	servo.SetMechanicalAngle(FOCCheck::FromDouble<T>(127.2)).Resolve();
	FOCCheck::Expect(servo.SpeedReferenceStatus() == ResultStatus::outOfRange, "the count at its limit reads outOfRange", __LINE__);
	servo.SetMechanicalAngle(FOCCheck::FromDouble<T>(126.8)).Resolve();
	FOCCheck::Expect(servo.SpeedReferenceStatus() == ResultStatus::outOfRange, "the loop stopped at the limit keeps the status until Reset", __LINE__);
	servo.Reset();
	FOCCheck::Expect(servo.SpeedReferenceStatus() == ResultStatus::ok, "Reset returns the count overflow status to ok", __LINE__);
	servo.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.0)).Resolve();
	FOCCheck::Expect(servo.SpeedReferenceStatus() == ResultStatus::ok, "a period after Reset is ok", __LINE__);
}


int main() {
	FloatSpeedOverflowChecks();
	CountOverflowStatusChecks();
	BeyondRangeChecks<float>("float");
	BeyondRangeChecks<IQ<24, 64>>("IQ24 table 64");
	UnitChecks<float>("float");
	UnitChecks<IQ<24, 64>>("IQ24 table 64");
	RefusedStatusChecks();
	MultiTurnFloatChecks();
	ScaleUnderCyclicChecks();
	CountLimitChecks();
	ShortWayChecks<float>("float");
	ShortWayChecks<IQ<24, 64>>("IQ24 table 64");
	MultiTurnCountChecks<float>("float", stateBound);
	MultiTurnCountChecks<IQ<24, 64>>("IQ24 table 64", stateBound);
	ReferenceRefusalChecks<float>("float");
	ReferenceRefusalChecks<IQ<24, 64>>("IQ24 table 64");
	return FOCCheck::Finish();
}
