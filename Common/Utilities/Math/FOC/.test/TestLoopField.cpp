#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <type_traits>


// Host checks for the field weakening and the maximum torque per ampere (Mtpa), against analytic and brute-force references.
//
// Mtpa. The reference is the torque on the current circle: at radius Is, id = Is cos g, iq = Is sin g, and the torque is
// T = psi iq + (Ld - Lq) id iq (the 1.5 p factor is dropped). A scan of 10000 angles g finds the sample with the largest torque, and
// (id_s, iq_s) is that sample. The maximum is the tangency point with the constant-torque curve, which the formula gives at its q
// current. Bounds, derived before the run:
//   - The argmax sample is one step from the true maximum g*, step dg = 2 pi / 10000 (the torque is smooth with one maximum on the
//     circle at g*, and the sample nearest to it is the largest). The current circle moves id and iq by at most Is dg per step, and
//     the formula's slope in iq is at most 1 (d/diq of c - sgn sqrt(c^2 + iq^2) is -sgn iq / sqrt(c^2 + iq^2)). So the formula at iq_s
//     differs from id_s by at most 2 Is dg for the scan's own resolution.
//   - The arithmetic of the tick (the squares, the sum, the root, the subtraction, and the rounding of c and iq_s to the number type)
//     is at most 8 eps (|c| + Is) against the double formula at the same quantized inputs; eps is the number type's epsilon (2^-Q for
//     IQ, the float epsilon). The rounding of iq_s adds eps Is to the scan comparison.
// Two checks per case: the tick against the double formula (bound 8 eps (|c| + Is)), and the tick against the scan (bound
// 2 Is dg + 8 eps (|c| + Is) + eps Is). The cases are an interior machine with Lq > Ld (psi 0.1, Ld 0.02, Lq 0.03: c = 5, the root
// is subtracted) and Lq < Ld (Ld 0.03, Lq 0.02: c = -5, the root is added). These are stated analytic constants, not a motor set:
// no interior-magnet set with a source exists in Math/Simulation/Motors. Both are inside the IQ<24, 64> range (|c| and Is up to 10).
//
// Mtpa, tick. A tick whose c^2 + iq^2 leaves the range outputs the zero vector: IQ<24, 64> with c = 5 and iq = 12 (169 > 128) gives
// every duty 0.5. A value inside the range gives a non-trivial duty.
//
// Field weakening. Constants of one motor, from the Decoupling option: fs 5000 Hz, Ld 0.02 H, Lq 0.03 H, psi 0.02 Wb, Vbus 24 V.
// crossD = 2 pi fs Lq / Vbus (39.27), crossQd = 2 pi fs Ld / Vbus (26.18), crossPsi = 2 pi fs psi / Vbus (26.18), each rounded once to
// the number type. The limit L = 0.1 per unit, the speed p = 0.01 turns per tick: M = L / p = 10. The voltage ratio of a reference
// (id, iq) is rho = sqrt((crossQd id + crossPsi)^2 + (crossD iq)^2) / M, and the limit holds at rho <= 1.
// The bound on |rho - 1| at the boundary, derived before the run: the centre -crossPsi / crossQd and the half width R crossQd^-1 are each
// rounded once, and the bound id is rounded to half an ulp. So the ellipse's left side is off by at most a few roundings of
// magnitude crossQd (times the half ulp of id) and of the squares: tol = 16 eps (1 + (crossQd + crossPsi + M) / M). The cases:
//   - inside: the references are unchanged and the bounds do not act;
//   - d above or below the bound (id = 0, id = -5): clamped to the bound, rho within tol of 1;
//   - q above the limit (iq = 1 and iq = -2): iq is clamped to M / crossD, the radicand is then about 0 (the imaginary root is
//     refused, not NaN), and the d bound collapses to the centre; rho within tol of 1, and no NaN;
//   - zero speed: no bounds, the references are unchanged even when outside the ellipse;
//   - the sign of the speed does not change the bounds (M uses |p|): identical bounds, exactly;
//   - IQ only: a radius M = 100 (speed 1e-3) is beyond the range, so the bounds do not bind and the references are unchanged;
//   - limit 0: the q reference is clamped to 0 exactly.
// A loop: the Decoupling option gives the constants, and VoltageLimited() reports the bound on the last tick. With the limit 0.5 the
// radius is M = 50 at speed 0.01, zero references are inside the ellipse, and the flag is false. With the limit 0 the references are
// clamped, and the flag is true. A NaN or negative limit is invalidParameter, an infinite one is outOfRange, and each keeps the
// previous limit.


namespace {

constexpr double pi = std::numbers::pi;
constexpr int scanSteps = 10000;
constexpr double busVolts = 24.0;
constexpr double sampleHz = 5000.0;
constexpr double motorLd = 0.02;
constexpr double motorLq = 0.03;
constexpr double motorPsi = 0.02;

// The machine epsilon of the number type: 2^-Q for IQ.
template<RealType T>
constexpr double Epsilon() {
	if constexpr (IQType<T>) {
		return 1.0 / static_cast<double>(int64(1) << T::q);
	} else {
		return static_cast<double>(std::numeric_limits<T>::epsilon());
	}
}


// Scans the torque on the current circle of radius is, and checks the MTPA id of the tick against the double formula and the scan.
template<RealType T>
void MtpaScanCase(const char* label, double psi, double ld, double lq, double is) {
	const double eps = Epsilon<T>();
	const double step = 2.0 * pi / static_cast<double>(scanSteps);
	const double k = lq - ld;
	const bool subtract = lq > ld;

	double bestTorque = -std::numeric_limits<double>::infinity();
	double bestId = 0.0;
	double bestIq = 0.0;
	for (int j = 0; j < scanSteps; j++) {
		double gamma = 2.0 * pi * static_cast<double>(j) / static_cast<double>(scanSteps);
		double id = is * std::cos(gamma);
		double iq = is * std::sin(gamma);
		double torque = psi * iq + (ld - lq) * id * iq;
		if (torque > bestTorque) {
			bestTorque = torque;
			bestId = id;
			bestIq = iq;
		}
	}

	T current = FOC::RoundOnce<T>(psi / (2.0 * k));
	T iqValue = FOCCheck::FromDouble<T>(bestIq);
	double c = FOCCheck::ToDouble(current);
	double iq = FOCCheck::ToDouble(iqValue);
	double magnitudeC = c < 0.0 ? -c : c;
	double reference = c - (subtract ? 1.0 : -1.0) * std::sqrt(c * c + iq * iq);
	double tick = FOCCheck::ToDouble(FOC::MtpaCurrent<T>(current, subtract, iqValue));

	double arithmeticBound = 8.0 * eps * (magnitudeC + is);
	FOCCheck::Report((std::string(label) + ": Mtpa tick against the double formula").c_str(), std::fabs(tick - reference),
		arithmeticBound, __LINE__);
	double scanBound = 2.0 * is * step + arithmeticBound + eps * is;
	FOCCheck::Report((std::string(label) + ": Mtpa tick against the torque scan").c_str(), std::fabs(tick - bestId), scanBound,
		__LINE__);
}


void MtpaScanChecks() {
	MtpaScanCase<float>("float, Lq > Ld, Is 2", 0.1, 0.02, 0.03, 2.0);
	MtpaScanCase<float>("float, Lq > Ld, Is 10", 0.1, 0.02, 0.03, 10.0);
	MtpaScanCase<float>("float, Lq < Ld, Is 2", 0.1, 0.03, 0.02, 2.0);
	MtpaScanCase<float>("float, Lq < Ld, Is 10", 0.1, 0.03, 0.02, 10.0);
	MtpaScanCase<IQ<24, 64>>("IQ24 table 64, Lq > Ld, Is 2", 0.1, 0.02, 0.03, 2.0);
	MtpaScanCase<IQ<24, 64>>("IQ24 table 64, Lq > Ld, Is 10", 0.1, 0.02, 0.03, 10.0);
	MtpaScanCase<IQ<24, 64>>("IQ24 table 64, Lq < Ld, Is 2", 0.1, 0.03, 0.02, 2.0);
	MtpaScanCase<IQ<24, 64>>("IQ24 table 64, Lq < Ld, Is 10", 0.1, 0.03, 0.02, 10.0);
}


// A loop with the Mtpa option: the q reference is set and the duties of one tick are returned.
template<RealType T>
FOC::LoopOut<T> MtpaLoopDuties(T iqReference) {
	using Pid = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Pid, Pid>().Mtpa(0.1, 0.02, 0.03)
			.SinePwm();
	}>;
	Drive drive;
	drive.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), iqReference).SetPhaseCurrents(T(0), T(0)).Resolve();
	return drive.Get();
}


template<RealType T>
void MtpaLoopChecks(const char* label) {
	// c^2 + iq^2 = 169 is beyond the range of IQ<24> (128) and inside float's: the refusal is an IQ check only.
	FOC::LoopOut<T> large = MtpaLoopDuties<T>(FOCCheck::FromDouble<T>(12.0));
	bool allHalf = large.duty[0] == T(0.5) && large.duty[1] == T(0.5) && large.duty[2] == T(0.5);
	if constexpr (IQType<T>) {
		FOCCheck::Expect(allHalf, (std::string(label) + ": Mtpa refuses c^2 + iq^2 beyond the range (zero vector)").c_str(), __LINE__);
	} else {
		FOCCheck::Expect(!allHalf, (std::string(label) + ": Mtpa does not refuse c^2 + iq^2 inside the range").c_str(), __LINE__);
	}

	FOC::LoopOut<T> accepted = MtpaLoopDuties<T>(FOCCheck::FromDouble<T>(3.0));
	bool moved = std::fabs(FOCCheck::ToDouble(accepted.duty[1]) - 0.5) > 0.01;
	FOCCheck::Expect(moved, (std::string(label) + ": Mtpa with iq 3 gives a non-zero vector").c_str(), __LINE__);
}


// The field weakening bounds of one motor, against the ellipse. See the comment at the top for the constants and the bound.
template<RealType T>
void FieldWeakeningCase(const char* label) {
	const double eps = Epsilon<T>();
	const double twoPi = 2.0 * pi;
	T crossD = FOC::RoundOnce<T>(twoPi * sampleHz * motorLq / busVolts);
	T crossQd = FOC::RoundOnce<T>(twoPi * sampleHz * motorLd / busVolts);
	T crossPsi = FOC::RoundOnce<T>(twoPi * sampleHz * motorPsi / busVolts);
	FOC::FieldWeakeningConstants<T> constants = FOC::MakeFieldWeakeningConstants<T>(crossD, crossQd, crossPsi);

	T limit = FOCCheck::FromDouble<T>(0.1);
	T speed = FOCCheck::FromDouble<T>(0.01);
	double radius = FOCCheck::ToDouble(limit) / FOCCheck::ToDouble(speed);
	double kQ = FOCCheck::ToDouble(crossQd);
	double kD = FOCCheck::ToDouble(crossD);
	double kPsi = FOCCheck::ToDouble(crossPsi);
	double tol = 16.0 * eps * (1.0 + (kQ + kPsi + radius) / radius);

	auto ratio = [&](T id, T iq) -> double {
		double a = kQ * FOCCheck::ToDouble(id) + kPsi;
		double b = kD * FOCCheck::ToDouble(iq);
		return std::sqrt(a * a + b * b) / radius;
	};
	auto check = [&](const char* name, T id, T iq, bool expectLimited) {
		FOC::FieldWeakeningBounds<T> bounds = FOC::FieldWeakeningLimit<T>(constants, limit, speed, iq);
		T idOut = id;
		T iqOut = iq;
		bool limited = FOC::FieldWeakeningApply<T>(bounds, idOut, iqOut);
		FOCCheck::Expect(limited == expectLimited, (std::string(label) + ": " + name + ", limited flag").c_str(), __LINE__);
		double error = std::fabs(ratio(idOut, iqOut) - 1.0);
		if (expectLimited) {
			FOCCheck::Report((std::string(label) + ": " + name + ", voltage on the ellipse").c_str(), error, tol, __LINE__);
		} else {
			FOCCheck::Expect(idOut == id && iqOut == iq, (std::string(label) + ": " + name + ", references unchanged").c_str(), __LINE__);
		}
	};

	check("inside the ellipse", FOCCheck::FromDouble<T>(-0.9), T(0), false);
	check("d above the bound", FOCCheck::FromDouble<T>(0.0), T(0), true);
	check("d below the bound", FOCCheck::FromDouble<T>(-5.0), T(0), true);
	check("q above the limit", FOCCheck::FromDouble<T>(-1.0), FOCCheck::FromDouble<T>(1.0), true);
	check("q below the limit", FOCCheck::FromDouble<T>(-1.0), FOCCheck::FromDouble<T>(-2.0), true);

	FOC::FieldWeakeningBounds<T> imaginary = FOC::FieldWeakeningLimit<T>(constants, limit, speed, FOCCheck::FromDouble<T>(1.0));
	FOCCheck::Expect(imaginary.idBound && imaginary.idLow <= imaginary.idHigh, (std::string(label) + ": no NaN bound beyond the q limit").c_str(),
		__LINE__);

	FOC::FieldWeakeningBounds<T> zero = FOC::FieldWeakeningLimit<T>(constants, limit, T(0), T(0));
	FOCCheck::Expect(!zero.iqBound && !zero.idBound, (std::string(label) + ": zero speed gives no bounds").c_str(), __LINE__);
	T idZeroSpeed = FOCCheck::FromDouble<T>(5.0);
	T iqZeroSpeed = FOCCheck::FromDouble<T>(5.0);
	bool zeroSpeedLimited = FOC::FieldWeakeningApply<T>(zero, idZeroSpeed, iqZeroSpeed);
	FOCCheck::Expect(!zeroSpeedLimited && idZeroSpeed == FOCCheck::FromDouble<T>(5.0) && iqZeroSpeed == FOCCheck::FromDouble<T>(5.0),
		(std::string(label) + ": zero speed leaves the references unchanged").c_str(), __LINE__);

	FOC::FieldWeakeningBounds<T> forward = FOC::FieldWeakeningLimit<T>(constants, limit, speed, T(0));
	FOC::FieldWeakeningBounds<T> backward = FOC::FieldWeakeningLimit<T>(constants, limit, -speed, T(0));
	FOCCheck::Expect(forward.idLow == backward.idLow && forward.idHigh == backward.idHigh && forward.iqBound == backward.iqBound,
		(std::string(label) + ": the bounds do not depend on the sign of the speed").c_str(), __LINE__);

	FOC::FieldWeakeningBounds<T> zeroLimit = FOC::FieldWeakeningLimit<T>(constants, T(0), speed, T(0));
	T idZero = T(0);
	T iqZero = FOCCheck::FromDouble<T>(0.5);
	bool clampedZero = FOC::FieldWeakeningApply<T>(zeroLimit, idZero, iqZero);
	FOCCheck::Expect(clampedZero && iqZero == T(0), (std::string(label) + ": limit 0 clamps the q reference to 0").c_str(), __LINE__);

	if constexpr (IQType<T>) {
		// The radius 1e-3 gives M = 100, whose square is beyond the IQ range: the bounds do not bind.
		FOC::FieldWeakeningBounds<T> unbound = FOC::FieldWeakeningLimit<T>(constants, limit, FOCCheck::FromDouble<T>(1e-3), T(0));
		FOCCheck::Expect(!unbound.iqBound && !unbound.idBound, (std::string(label) + ": a radius beyond the range does not bind").c_str(),
			__LINE__);
	}
}


// A loop with the Decoupling and FieldWeakening options. The speed is 0.01 turns per tick (the mechanical step 0.0025 at 4 pole pairs).
template<RealType T>
void FieldWeakeningLoopChecks(const char* label) {
	using Pid = PID::Controller<+[] {
		return PID::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<Pid, Pid>()
			.Decoupling(motorLd, motorLq, motorPsi, sampleHz, busVolts).FieldWeakening().SinePwm();
	}>;
	Drive drive;

	FOCCheck::Expect(drive.SetVoltageLimit(0.5f) == ResultStatus::ok, (std::string(label) + ": limit 0.5 is accepted").c_str(), __LINE__);
	FOCCheck::Expect(drive.SetVoltageLimit(-1.0f) == ResultStatus::invalidParameter,
		(std::string(label) + ": a negative limit is invalidParameter").c_str(), __LINE__);
	FOCCheck::Expect(drive.SetVoltageLimit(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter,
		(std::string(label) + ": a NaN limit is invalidParameter").c_str(), __LINE__);
	FOCCheck::Expect(drive.SetVoltageLimit(std::numeric_limits<float>::infinity()) == ResultStatus::outOfRange,
		(std::string(label) + ": an infinite limit is outOfRange").c_str(), __LINE__);

	for (int tick = 0; tick < 5; tick++) {
		double mechanical = 0.0025 * static_cast<double>(tick);
		drive.SetMechanicalAngle(FOCCheck::FromDouble<T>(mechanical)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	FOCCheck::Expect(!drive.VoltageLimited(), (std::string(label) + ": limit 0.5 at zero references is not limited").c_str(), __LINE__);

	FOCCheck::Expect(drive.SetVoltageLimit(0.0f) == ResultStatus::ok, (std::string(label) + ": limit 0 is accepted").c_str(), __LINE__);
	drive.SetMechanicalAngle(FOCCheck::FromDouble<T>(0.0125)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	FOCCheck::Expect(drive.VoltageLimited(), (std::string(label) + ": limit 0 at a speed is limited").c_str(), __LINE__);
}

}


int main() {
	MtpaScanChecks();
	MtpaLoopChecks<float>("float");
	MtpaLoopChecks<IQ<24, 64>>("IQ24 table 64");

	FieldWeakeningCase<float>("float");
	FieldWeakeningCase<IQ<24, 64>>("IQ24 table 64");
	FieldWeakeningLoopChecks<float>("float");
	FieldWeakeningLoopChecks<IQ<24, 64>>("IQ24 table 64");

	return FOCCheck::Finish();
}
