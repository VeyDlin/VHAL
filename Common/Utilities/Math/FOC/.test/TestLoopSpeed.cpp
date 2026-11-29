#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdio>
#include <limits>


// Host checks for the speed loops (SpeedLoop on the current path, SpeedScale on the voltage path) and for the alignment in current
// mode. The controllers are proportional, so each output is a product that the test writes out.
//
// Bounds, fixed before the run.
// (A) Speed of a period. The speed is the sum of the wrapped angle changes of the period, which for a constant change w per tick is
// r w (r = ratio = 4). The angle given to the loop is the double value's fraction, quantized once to the number type. A float rounds
// to half an ulp below 1 (2^-25 = 3.0e-8); an IQ<24> takes a float (3.0e-8) and then its own half LSB (3.0e-8). The speed of a period
// is the difference of its last and first angle, so it carries two quantizations: 6.0e-8 for float and 1.2e-7 for IQ. The bounds are
// 1e-7 and 2.5e-7. The changes are +0.04 and -0.03 per tick from 0.9, so the angle wraps across 1 in the first period of each.
// (B) Speed reference. With a constant angle (speed 0), the speed controller's output is Kps r / f (r turns per second, f the
// controller's rate, 1000 Hz). The current loop's q output with zero current is Kc times that, and at electrical angle 0 the duty of
// phase b is 0.5 + (sqrt3/2) vq. With Kps = 0.2, r = 500, Kc = 0.5: vq = 0.05 and the duty is 0.5 + 0.0433013 = 0.5433013. The
// bound is 2e-5: the products and the sum round by a few LSB (IQ<24> LSB 6e-8), far below it.
// (C) SpeedScale: the same speed controller sets the voltage, vq = Kps r / f = 0.05 with Kps = 0.1, so the duty is
// 0.5 + 0.8660254 x 0.05 = 0.5433013; the VoltageMode command given with SetCommand (0.3) is replaced and not used. The bound is 2e-5.
// (D) Refusals (R1). NaN is invalidParameter in float and IQ. In IQ, 1e6 turns per second is 1000 per period, beyond the range 128,
// so it is outOfRange. Each keeps the previous reference, so the duty of (B) is unchanged: the bound is 2e-5.
// (E) Alignment in current mode with id reference 0.2 and Kc = 0.5: vd = Kc (0.2 - 0) = 0.1 at electrical angle 0, so the duties are
// 0.5 + vd = 0.6 for phase a and 0.5 - vd / 2 = 0.45 for phases b and c. The alignment is done after its 3 ticks, and with the zero
// at the held angle (0.3) and the references at zero, the duties are 0.5. The bound is 2e-5.
namespace {


constexpr double sqrt3Half = 0.8660254037844386;
constexpr double dutyBound = 2e-5;


// The fraction of a turn of a double, as the sensor's wrap reads it.
double Fraction(double turns) {
	return turns - std::floor(turns);
}


// (A): the speed of every period after the first chunk is four times the change per tick.
template<typename T>
void SpeedMeasureChecks(const char* name, double bound) {
	using Pid = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.2f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<Pid>(4).SinePwm();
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
	using Pid = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.2f).FixedRate(1000);
	}>;
	using Current = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.5f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).CurrentSense().template CurrentLoop<Current, Current>().template SpeedLoop<Pid>(1).SinePwm();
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
	using Pid = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.1f).FixedRate(1000);
	}>;
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(1).VoltageMode().SinePwm().template SpeedScale<Pid>(1);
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


int main() {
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
