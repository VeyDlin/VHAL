#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <concepts>
#include <cstdio>
#include <limits>


// Host checks for the speed loops (SpeedLoop on the current path, SpeedScale on the voltage path) and for the alignment in current
// mode. The controllers are proportional, so each output is a product that the test writes out.
//
// Bounds, fixed before the run.
// (A) Speed of a period. The speed is the sum of the wrapped angle changes of the period, which for a constant change w per tick is
// r w (r = ratio = 4). The angle given to the loop is the double value's fraction, rounded once to the number type. The changes are
// +0.04 and -0.03 per tick from 0.9, so the angle wraps across 1 in the first period of each.
// Float, worst case, bound 1e-7: the two angles of the period are each rounded to half an ulp below 1 (2^-25 = 3.0e-8), 6.0e-8 in all.
// The four differences of consecutive angles round by half an ulp of their magnitude (at most 0.04, so at most 2^-29 = 1.9e-9 each):
// 7.6e-9 in all. A wrap adds 1 to a difference of about -0.96: both operands lie in [0.5, 1), within a factor of two, so the
// difference is exact, and 1 plus the exact -0.96 is exact too (it is a multiple of 2^-24 below 1). The four partial sums are at most
// 0.16 and round by half an ulp of their magnitude (at most 2^-27 = 7.5e-9 each): 3.0e-8 in all. The total is 9.8e-8, below 1e-7.
// IQ<24>, bound 2.5e-7: a float angle (3.0e-8) and then its own rounding to the raw LSB (half of 2^-24, 3.0e-8) for each angle, 1.2e-7
// in all; the differences and sums of the raw values are exact, and the wrap is exact too. The total is 1.2e-7, below 2.5e-7.
// (B) Speed reference. With a constant angle (speed 0), the speed controller's output is Kps r / f (r turns per second, f the
// controller's rate, 1000 Hz). The current loop's q output with zero current is Kc times that, and at electrical angle 0 the duty of
// phase b is 0.5 + (sqrt3/2) vq. With Kps = 0.2, r = 500, Kc = 0.5: vq = 0.05 and the duty is 0.5 + 0.0433013 = 0.5433013. The
// bound is 2e-5: the products and the sum round by a few LSB (IQ<24> LSB 6e-8), far below it.
// (C) SpeedScale: the same speed controller sets the voltage, vq = Kps r / f = 0.05 with Kps = 0.1, so the duty is
// 0.5 + 0.8660254 x 0.05 = 0.5433013; the VoltageMode command given with SetCommand (0.3) is replaced and not used. The bound is 2e-5.
// (D) Refusals. NaN is invalidParameter in float and IQ. In IQ, 1e6 turns per second is 1000 per period, beyond the range 128,
// so it is outOfRange. Each keeps the previous reference, so the duty of (B) is unchanged: the bound is 2e-5.
// (E) Alignment in current mode with id reference 0.2 and Kc = 0.5: vd = Kc (0.2 - 0) = 0.1 at electrical angle 0, so the duties are
// 0.5 + vd = 0.6 for phase a and 0.5 - vd / 2 = 0.45 for phases b and c. The alignment is done after its 3 ticks, and with the zero
// at the held angle (0.3) and the references at zero, the duties are 0.5. The bound is 2e-5.
namespace {


constexpr double sqrt3Half = 0.8660254037844386;
constexpr double dutyBound = 2e-5;
// The integral action (I): derived in the comment of IntegralLimitChecks.
constexpr double integralBound = 3e-7;


// The fraction of a turn of a double, as the sensor's wrap reads it.
double Fraction(double turns) {
	return turns - std::floor(turns);
}


// (A): the speed of every period after the first chunk is four times the change per tick.
template<typename T>
void SpeedMeasureChecks(const char* name, double bound) {
	using PidController = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.2f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<PidController>(4).SinePwm();
	}>;

	const double changes[2] = {0.04, -0.03};
	for (double change : changes) {
		Loop loop;
		double maxError = 0.0;
		int tick = 0;
		// Chunks of four ticks. The first tick of the run only sets the previous angle, so the period that ends on the first tick of
		// chunk k (k >= 1) covers the four changes before it, and its speed is 4 change.
		for (int chunk = 0; chunk < 6; ++chunk) {
			for (int step = 0; step < 4; ++step) {
				double turns = 0.9 + change * static_cast<double>(tick);
				loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(Fraction(turns))).SetPhaseCurrents(T(0), T(0)).Resolve();
				tick++;
			}
			if (chunk > 0) {
				double error = std::fabs(FOCCheck::ToDouble(loop.GetSpeed()) - 4.0 * change);
				if (error > maxError) {
					maxError = error;
				}
			}
		}
		char label[160];
		std::snprintf(label, sizeof label, "SpeedLoop measures the period change %s (change %+.2f per tick, wrap across 1)", name, change);
		FOCCheck::Report(label, maxError, bound, __LINE__);
	}
}


// (B) and (D): the speed reference in turns per second reaches the current loop, and the refusals keep it.
template<typename T>
void SpeedReferenceChecks(const char* name) {
	using PidController = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.2f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<PidController>(1).SinePwm();
	}>;

	Loop loop;
	ResultStatus status = loop.SetSpeedReference(500.0f);
	FOCCheck::Expect(status == ResultStatus::ok, "SetSpeedReference accepts 500 turns per second", __LINE__);
	for (int tick = 0; tick < 4; ++tick) {
		loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	double duty = FOCCheck::ToDouble(loop.Get().duty[1]);
	double expected = 0.5 + sqrt3Half * 0.5 * 0.2 * 0.5;
	char label[160];
	std::snprintf(label, sizeof label, "SpeedLoop reference 500 turns per second is the iq reference, duty of phase b %s", name);
	FOCCheck::Report(label, std::fabs(duty - expected), dutyBound, __LINE__);

	ResultStatus refused = loop.SetSpeedReference(std::numeric_limits<float>::quiet_NaN());
	FOCCheck::Expect(refused == ResultStatus::invalidParameter, "SetSpeedReference refuses NaN with invalidParameter", __LINE__);
	for (int tick = 0; tick < 2; ++tick) {
		loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	std::snprintf(label, sizeof label, "a refused NaN keeps the previous reference %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - expected), dutyBound, __LINE__);

	if constexpr (IQType<T>) {
		ResultStatus beyond = loop.SetSpeedReference(1.0e6f);
		FOCCheck::Expect(beyond == ResultStatus::outOfRange, "SetSpeedReference refuses 1e6 turns per second in IQ with outOfRange", __LINE__);
		for (int tick = 0; tick < 2; ++tick) {
			loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
		}
		std::snprintf(label, sizeof label, "a refused value keeps the previous reference %s", name);
		FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - expected), dutyBound, __LINE__);
	}
}


// (C): the speed loop on the voltage path sets the q voltage; the command given with SetCommand is not used.
template<typename T>
void SpeedScaleChecks(const char* name) {
	using PidController = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.1f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).VoltageMode().SinePwm().template SpeedScale<PidController>(1);
	}>;

	Loop loop;
	loop.SetCommand(RealFrom<T>(0.3f)).SetSpeedReference(500.0f);
	for (int tick = 0; tick < 4; ++tick) {
		loop.SetMechanicalAngle(T(0)).Resolve();
	}
	double expected = 0.5 + sqrt3Half * 0.1 * 0.5;
	char label[160];
	std::snprintf(label, sizeof label, "SpeedScale sets the voltage from the speed error, the command is not used %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - expected), dutyBound, __LINE__);
}


// (E): the alignment in current mode holds the id reference at electrical angle zero, then sets the zero to the held angle.
template<typename T>
void CurrentAlignmentChecks(const char* name) {
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).Alignment(3, 0.2f).CurrentSense().template CurrentLoop<Current, Current>().SinePwm();
	}>;

	Loop loop;
	loop.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	FOCCheck::Expect(!loop.IsAligned(), "current alignment is not done after one of its three ticks", __LINE__);
	loop.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	FOCCheck::Expect(!loop.IsAligned(), "current alignment is not done after two of its three ticks", __LINE__);

	double alpha = 0.1;
	loop.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	FOCCheck::Expect(loop.IsAligned(), "current alignment is done after its three ticks", __LINE__);
	char label[160];
	std::snprintf(label, sizeof label, "current alignment holds the id reference at electrical angle zero, phase a %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[0]) - (0.5 + alpha)), dutyBound, __LINE__);
	std::snprintf(label, sizeof label, "current alignment holds the id reference at electrical angle zero, phase b %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - (0.5 - alpha / 2.0)), dutyBound, __LINE__);

	loop.SetCurrentReference(T(0), T(0)).SetMechanicalAngle(RealFrom<T>(0.3f)).Resolve();
	std::snprintf(label, sizeof label, "after the alignment the zero is the held angle: duties are 0.5 %s", name);
	double worst = 0.0;
	for (int phase = 0; phase < 3; ++phase) {
		double error = std::fabs(FOCCheck::ToDouble(loop.Get().duty[phase]) - 0.5);
		if (error > worst) {
			worst = error;
		}
	}
	FOCCheck::Report(label, worst, dutyBound, __LINE__);
}


}


// (I) Integral action in a speed loop, with the output limit and the integrator limit. The speed controller has Ki = 10 at 100 Hz
// (Ki Ts = 0.1) and no proportional term; the speed is zero (the shaft is still), the reference is 10 turns per second, so the speed
// reference per period is 0.1, and the integrator adds Ki Ts x 0.1 = 0.01 at every period. The period is one tick, so after k ticks
// the output is 0.01 k. The current loop is proportional with Kc = 1, so the duty of phase b at electrical angle zero is
// 0.5 + (sqrt3/2) iq. Three loops: no limit (tick 10: iq 0.1, duty 0.5866025); an output limit of 0.05 (the output is clamped from tick 5
// on, duty 0.5 + 0.0433013 = 0.5433013 at tick 10, the integrator keeps growing); an integrator limit of 0.03 (the integrator holds
// at 0.03 from tick 3, duty 0.5 + 0.0259808 = 0.5259808 at tick 10). Derived bound 3e-7: the integrator adds one rounding of at most
// half an LSB (3e-8) per period in IQ<24>, eleven periods give 3.3e-7 at most, and the duty gains at most 0.87 (sqrt3/2) of that
// error: 2.9e-7, below 3e-7.
template<typename T>
void IntegralLimitChecks(const char* name) {
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Plain = PID::Controller<+[] {
		return PID::Builder<T>().Integral(10.0f).FixedRate(100);
	}>;
	using Clamped = PID::Controller<+[] {
		return PID::Builder<T>().Integral(10.0f).OutputLimits(-0.05f, 0.05f).FixedRate(100);
	}>;
	using Held = PID::Controller<+[] {
		return PID::Builder<T>().Integral(10.0f).IntegratorLimits(-0.03f, 0.03f).FixedRate(100);
	}>;
	using PlainLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<Plain>(1).SinePwm();
	}>;
	using ClampedLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<Clamped>(1).SinePwm();
	}>;
	using HeldLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<Held>(1).SinePwm();
	}>;

	char label[160];
	PlainLoop plain;
	plain.SetSpeedReference(10.0f);
	for (int tick = 0; tick < 11; ++tick) {
		plain.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	std::snprintf(label, sizeof label, "integral action: the output after ten periods is 0.1, duty of phase b %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(plain.Get().duty[1]) - (0.5 + sqrt3Half * 0.1)), integralBound, __LINE__);

	ClampedLoop clamped;
	clamped.SetSpeedReference(10.0f);
	for (int tick = 0; tick < 11; ++tick) {
		clamped.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	std::snprintf(label, sizeof label, "output limit 0.05: the output is clamped after ten periods, duty of phase b %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(clamped.Get().duty[1]) - (0.5 + sqrt3Half * 0.05)), integralBound, __LINE__);

	HeldLoop held;
	held.SetSpeedReference(10.0f);
	for (int tick = 0; tick < 11; ++tick) {
		held.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	std::snprintf(label, sizeof label, "integrator limit 0.03: the integrator holds, duty of phase b %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(held.Get().duty[1]) - (0.5 + sqrt3Half * 0.03)), integralBound, __LINE__);
}


// (H) A period of four ticks holds the output between periods. The speed controller has P = 1 at 250 Hz, the period is four ticks, and the
// reference is 0.1 turn per second, so 0.1 / 250 = 4e-4 per period. The first period ends on tick 4 (tick 0 only primes the speed); the
// output is 4e-4 from tick 4 to tick 7, and the duty of phase b is 0.5 + (sqrt3/2) 4e-4 = 0.5003464 (the current loop has Kc = 1). The
// reference is 0.2 turn per second from tick 5, so the output changes only at tick 8, to 8e-4, duty 0.5 + (sqrt3/2) 8e-4 = 0.5006928. The
// bound is 2e-7. Before tick 4 the output is zero: the duty is 0.5 exactly. Derived bound 2e-7: the reference per period, 0.1 / 250 or
// 0.2 / 250, is computed in float (an error of about 1e-10) and rounded to the nearest IQ<24> LSB, so it is off by at most 3e-8; the
// proportional and current gains are 1, so it reaches vq unchanged. Then sqrt3/2 times vq gives an error of 2.6e-8, the product rounds
// by at most 3e-8 and the duty sum by another 3e-8: 8.6e-8 in all, below 2e-7. Float is finer.
template<typename T>
void PeriodHoldChecks(const char* name) {
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(1000);
	}>;
	using Speed = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(1.0f).FixedRate(250);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<Speed>(4).SinePwm();
	}>;

	Loop loop;
	loop.SetSpeedReference(0.1f);
	for (int tick = 0; tick < 4; ++tick) {
		loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
		if (tick == 3) {
			FOCCheck::Report("a period of four ticks holds the output before its end: duty of phase b is 0.5",
				std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - 0.5), 2e-7, __LINE__);
		}
	}
	for (int tick = 4; tick < 8; ++tick) {
		if (tick == 5) {
			loop.SetSpeedReference(0.2f);
		}
		loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	char label[160];
	std::snprintf(label, sizeof label, "the first period sets the output, held until its end (tick 7): duty %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - (0.5 + sqrt3Half * 4e-4)), 2e-7, __LINE__);
	loop.SetMechanicalAngle(T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	std::snprintf(label, sizeof label, "the next period at tick 8 takes the new reference: duty %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - (0.5 + sqrt3Half * 8e-4)), 2e-7, __LINE__);
}


// (R) The alignment in current mode restores the loop's own id reference when it ends. The reference is set to 0.1 before the
// procedure (which holds 0.2 for its three ticks); after the procedure, with no SetCurrentReference, the d current is 0.1 again. At
// electrical angle zero (the zero is the held angle 0.3) with Kc = 0.5 and zero current, vd = 0.5 x 0.1 = 0.05: duty of phase a is
// 0.5 + vd = 0.55 and of phase b 0.5 - vd / 2 = 0.475. The bound is 2e-5.
template<typename T>
void RestoredReferenceChecks(const char* name) {
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).Alignment(3, 0.2f).CurrentSense().template CurrentLoop<Current, Current>().SinePwm();
	}>;

	Loop loop;
	loop.SetCurrentReference(RealFrom<T>(0.1f), T(0));
	for (int tick = 0; tick < 3; ++tick) {
		loop.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	FOCCheck::Expect(loop.IsAligned(), "the current alignment is done after its three ticks (restore check)", __LINE__);
	loop.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	char label[160];
	std::snprintf(label, sizeof label, "after the alignment the loop's own id reference (0.1) is restored: duty of phase a %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[0]) - 0.55), dutyBound, __LINE__);
	std::snprintf(label, sizeof label, "after the alignment the loop's own id reference (0.1) is restored: duty of phase b %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(loop.Get().duty[1]) - 0.475), dutyBound, __LINE__);
}


// (F) and (G) A reference set during the alignment, or after its last tick and before the next Resolve, is the one the loop keeps. The
// reference is 0.1 before the procedure (which holds 0.2), and 0.3 is set in (F) after its first tick and in (G) after its last. At
// electrical angle zero (the zero is the held angle 0.3) with Kc = 0.5 and zero current, vd = 0.5 x 0.3 = 0.15: duty of phase a is
// 0.5 + vd = 0.65. Bound 4e-7: float rounds 0.3 by at most 1.5e-8, Kc halves that, and the sum rounds by at most half an ulp of 0.65
// (3e-8), 4e-8 in all. IQ<24> has the LSB 2^-24 = 6e-8: the value rounds by at most half an LSB and the chain of products and sums
// adds at most six LSB in all, 3.6e-7, below 4e-7.
template<typename T>
void ReferenceSetDuringProcedureChecks(const char* name) {
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).Alignment(3, 0.2f).CurrentSense().template CurrentLoop<Current, Current>().SinePwm();
	}>;
	const double keptBound = 4e-7;

	Loop during;
	during.SetCurrentReference(RealFrom<T>(0.1f), T(0));
	during.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	during.SetCurrentReference(RealFrom<T>(0.3f), T(0));
	for (int tick = 0; tick < 2; ++tick) {
		during.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	during.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	char label[160];
	std::snprintf(label, sizeof label, "a reference set during the alignment is kept after it: duty of phase a %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(during.Get().duty[0]) - 0.65), keptBound, __LINE__);

	Loop after;
	after.SetCurrentReference(RealFrom<T>(0.1f), T(0));
	for (int tick = 0; tick < 3; ++tick) {
		after.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	after.SetCurrentReference(RealFrom<T>(0.3f), T(0));
	after.SetMechanicalAngle(RealFrom<T>(0.3f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	std::snprintf(label, sizeof label, "a reference set after the last alignment tick is kept: duty of phase a %s", name);
	FOCCheck::Report(label, std::fabs(FOCCheck::ToDouble(after.Get().duty[0]) - 0.65), keptBound, __LINE__);
}


// (F) A gap in the ticks: the loop is stopped and started, or one tick has a NaN angle (float). The angle is 0.36 when the gap starts,
// and is 0.66 after it, with the same angle on every tick after the gap. A tick of the gap does not step the loop, so the first tick
// after it has no previous angle (Loop.md): the period after the gap then sums the differences of the constant angle, which are exactly
// zero in every number type, and its speed is 0. The bound is 1e-6 turns per period, far below the 0.3 turns of the move.
template<typename T, typename Loop>
double GapSpeed(bool stopped) {
	Loop loop;
	for (int tick = 0; tick < 5; ++tick) {
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.2 + 0.04 * static_cast<double>(tick))).Resolve();
	}
	if (stopped) {
		loop.Stop().SetMechanicalAngle(FOCCheck::FromDouble<T>(0.66)).Resolve();
		loop.Start();
	} else {
		if constexpr (std::floating_point<T>) {
			loop.SetMechanicalAngle(std::numeric_limits<T>::quiet_NaN()).Resolve();
		}
	}
	for (int tick = 0; tick < 5; ++tick) {
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.66)).Resolve();
	}
	return FOCCheck::ToDouble(loop.GetSpeed());
}


template<typename T>
void GapChecks(const char* name) {
	using PidController = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.2f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using CurrentPath = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<PidController>(4).SinePwm();
	}>;
	using VoltagePath = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).VoltageMode().template SpeedScale<PidController>(4).SinePwm();
	}>;

	char label[160];
	std::snprintf(label, sizeof label, "SpeedLoop: the first period after Start has no speed of the stop %s", name);
	FOCCheck::Report(label, std::fabs(GapSpeed<T, CurrentPath>(true)), 1e-6, __LINE__);

	std::snprintf(label, sizeof label, "SpeedScale: the first period after Start has no speed of the stop %s", name);
	FOCCheck::Report(label, std::fabs(GapSpeed<T, VoltagePath>(true)), 1e-6, __LINE__);

	if constexpr (std::floating_point<T>) {
		std::snprintf(label, sizeof label, "SpeedLoop: a NaN tick drops the previous angle %s", name);
		FOCCheck::Report(label, std::fabs(GapSpeed<T, CurrentPath>(false)), 1e-6, __LINE__);

		std::snprintf(label, sizeof label, "SpeedScale: a NaN tick drops the previous angle %s", name);
		FOCCheck::Report(label, std::fabs(GapSpeed<T, VoltagePath>(false)), 1e-6, __LINE__);
	}
}


int main() {
	GapChecks<float>("float");
	GapChecks<IQ<24, 64>>("IQ24 table 64");
	RestoredReferenceChecks<float>("float");
	RestoredReferenceChecks<IQ<24, 64>>("IQ24 table 64");
	ReferenceSetDuringProcedureChecks<float>("float");
	ReferenceSetDuringProcedureChecks<IQ<24, 64>>("IQ24 table 64");
	IntegralLimitChecks<float>("float");
	IntegralLimitChecks<IQ<24, 64>>("IQ24 table 64");
	PeriodHoldChecks<float>("float");
	PeriodHoldChecks<IQ<24, 64>>("IQ24 table 64");
	SpeedMeasureChecks<float>("float", 1e-7);
	SpeedMeasureChecks<IQ<24, 64>>("IQ24 table 64", 2.5e-7);
	SpeedReferenceChecks<float>("float");
	SpeedReferenceChecks<IQ<24, 64>>("IQ24 table 64");
	SpeedScaleChecks<float>("float");
	SpeedScaleChecks<IQ<24, 64>>("IQ24 table 64");
	CurrentAlignmentChecks<float>("float");
	CurrentAlignmentChecks<IQ<24, 64>>("IQ24 table 64");
	return FOCCheck::Finish();
}
