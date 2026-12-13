#include "FOCCheck.h"
#include <Utilities/Math/Foc/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <type_traits>


// Host checks for the field weakening and the maximum torque per ampere (Mtpa), against analytic and brute-force references.
//
// Mtpa, the scan. The reference is the torque on the current circle: at radius Is, id = Is cos g, iq = Is sin g, and the torque is
// T = psi iq + (Ld - Lq) id iq (the 1.5 p factor is dropped). A scan of 10000 angles g finds the sample with the largest torque, and
// (id_s, iq_s) is that sample. The scan finds the maximum only when the torque has one maximum on the circle. For the cases here it
// does: T = Is sin g (psi + (Ld - Lq) Is cos g), whose critical points are one maximum and one minimum. For Is = 10 the maximum is at
// g = 2 pi / 3 with Lq > Ld and at g = pi / 3 with Lq < Ld; for Is = 2 it is at g = 1.76 rad with Lq > Ld and at g = 1.38 rad with Lq < Ld.
// Bounds, derived before the run:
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
// Mtpa, the closed form. At Is = 10 with c = 5 and iq = sqrt(75): id = 5 - sqrt(25 + 75) = -5 exactly (Lq > Ld), and with c = -5 and
// the root added, id = -5 + 10 = +5 (Lq < Ld). Bound: the tick's arithmetic, 8 eps (|c| + Is), plus the quantization of iq, whose error
// (at most half an LSB, slope iq / Is = 0.87 at most 1) adds eps Is: 8 eps (|c| + Is) + eps Is.
//
// Mtpa, the formula's value. c = 12 with iq = 1 gives 12 - sqrt(145), and c = 5 with iq = 15 gives 5 - sqrt(250); c = -60 with iq = 40
// and the root subtracted gives -60 - sqrt(5200) = -132.1, beyond the IQ range of 128. The bound for the first two: 2 eps (|c| + |iq|).
// For an IQ the third is held at the range limit (raw minimum, -128) and limited. A float keeps the value (its range is larger), and is
// not limited; its bound is 2 eps (|c| + |iq|).
//
// Mtpa, the loop. The duty of a loop with Mtpa is the duty of the plain loop (no Mtpa) given the formula's d reference: the two loops
// hold the same references, and the arithmetic is the same, so the bound is 0 (exact equality). The reference is -8 A for c = 5 and iq = 12
// (5 - sqrt(169) = -8 exact in both types), and MtpaCurrent's value for iq = 3 (the same function, so the loop wiring alone is checked).
// A loop with c = -60 and iq = 40 reads MtpaLimited() true for an IQ and false for a float; a stopped loop and a NaN input read false.
//
// Mtpa, the constants from Decoupling. Mtpa() takes c = crossPsi / (2 (crossD - crossQd)) from the Decoupling coefficients of the motor
// Ld 0.02 H, Lq 0.03 H, psi 0.02 Wb, fs 5 kHz, Vbus 24 V: c = 0.02 / (2 * 0.01) = 1 A, subtract true. The coefficients are rounded once
// each; the difference crossD - crossQd is crossD / 3 (13.1), so its rounding is a small fraction of c; the quotient is rounded once:
// the bound is 4 eps |c|.
//
// Mtpa with field weakening. A loop with Decoupling, Mtpa() and FieldWeakening, at speed 0.01 turns per tick, with the limit 0.1 per unit
// and the q reference 3 A. The q bound is M / crossD = 0.2546 A, and the d bound with that q is the single point centre = -1 A (R = 0 to
// within the bound derived in the case).
// The loop's applied references (the q reference clamped to the q bound, the d reference the formula's value from that q, clamped to
// the d bound) are set on a plain loop, which then gives the same duties: bound 0.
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
//   - IQ only: the speed 5e-4 gives M = 200, beyond the IQ range (128): the q bound M / crossD = 5.09 A and the d bound [-8.64, 6.64] A
//     both apply, each within its derived bound (see the case);
//   - limit 0: the q reference is clamped to 0 exactly.
// A loop: the Decoupling option gives the constants, and VoltageLimited() reports the bound on the last tick. With the limit 0.5 the
// radius is M = 50 at speed 0.01, zero references are inside the ellipse, and the flag is false. With the limit 0 the references are
// clamped, and the flag is true. A NaN or negative limit is invalidParameter, an infinite one is outOfRange, and each keeps the
// previous limit. A limit above the linear range of the modulator is outOfRange: 0.6 with the sine PWM, and 0.58 with the space vector
// (its linear limit is 1/sqrt3 = 0.57735), each keeping the previous limit.
// The first tick. A shaft steady at 0.25 electrical turns (0.0625 mechanical at 4 pole pairs) with the limit 0.1 and zero references:
// the first tick, after build, Stop and Start, is not limited and gives duties of 0.5 exactly (no decoupling term: a term 0.25 (crossQd 0
// + crossPsi) = 6.5 would saturate the voltage).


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

	T current = Foc::RoundOnce<T>(psi / (2.0 * k));
	T iqValue = FocCheck::FromDouble<T>(bestIq);
	double c = FocCheck::ToDouble(current);
	double iq = FocCheck::ToDouble(iqValue);
	double magnitudeC = c < 0.0 ? -c : c;
	double reference = c - (subtract ? 1.0 : -1.0) * std::sqrt(c * c + iq * iq);
	double tick = FocCheck::ToDouble(Foc::MtpaCurrent<T>(current, subtract, iqValue).id);

	double arithmeticBound = 8.0 * eps * (magnitudeC + is);
	FocCheck::Report((std::string(label) + ": Mtpa tick against the double formula").c_str(), std::fabs(tick - reference),
		arithmeticBound, __LINE__);
	double scanBound = 2.0 * is * step + arithmeticBound + eps * is;
	FocCheck::Report((std::string(label) + ": Mtpa tick against the torque scan").c_str(), std::fabs(tick - bestId), scanBound,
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


// The tick of the function against the closed forms, the formula's values, and the range limit.
template<RealType T>
void MtpaTickChecks(const char* label) {
	const double eps = Epsilon<T>();
	std::string prefix = std::string(label) + ": ";

	T current5 = Foc::RoundOnce<T>(5.0);
	T currentMinus5 = Foc::RoundOnce<T>(-5.0);
	T iqClosed = FocCheck::FromDouble<T>(std::sqrt(75.0));
	double closedBound = 8.0 * eps * (5.0 + 10.0) + eps * 10.0;
	double closedId = FocCheck::ToDouble(Foc::MtpaCurrent<T>(current5, true, iqClosed).id);
	FocCheck::Report((prefix + "Mtpa closed form, Lq > Ld, Is 10: id -5").c_str(), std::fabs(closedId + 5.0), closedBound, __LINE__);
	double closedIdNegative = FocCheck::ToDouble(Foc::MtpaCurrent<T>(currentMinus5, false, iqClosed).id);
	FocCheck::Report((prefix + "Mtpa closed form, Lq < Ld, Is 10: id +5").c_str(), std::fabs(closedIdNegative - 5.0), closedBound,
		__LINE__);

	T current12 = Foc::RoundOnce<T>(12.0);
	T iq1 = FocCheck::FromDouble<T>(1.0);
	double formula12 = 12.0 - std::sqrt(145.0);
	double formulaBound12 = 2.0 * eps * (12.0 + 1.0);
	double value12 = FocCheck::ToDouble(Foc::MtpaCurrent<T>(current12, true, iq1).id);
	FocCheck::Report((prefix + "Mtpa c 12, iq 1 gives the formula's id").c_str(), std::fabs(value12 - formula12), formulaBound12,
		__LINE__);

	T current5Again = Foc::RoundOnce<T>(5.0);
	T iq15 = FocCheck::FromDouble<T>(15.0);
	double formula5 = 5.0 - std::sqrt(250.0);
	double formulaBound5 = 2.0 * eps * (5.0 + 15.0);
	double value5 = FocCheck::ToDouble(Foc::MtpaCurrent<T>(current5Again, true, iq15).id);
	FocCheck::Report((prefix + "Mtpa c 5, iq 15 gives the formula's id").c_str(), std::fabs(value5 - formula5), formulaBound5, __LINE__);

	T currentMinus60 = Foc::RoundOnce<T>(-60.0);
	T iq40 = FocCheck::FromDouble<T>(40.0);
	Foc::MtpaResult<T> beyond = Foc::MtpaCurrent<T>(currentMinus60, true, iq40);
	if constexpr (IQType<T>) {
		FocCheck::Expect(beyond.limited && beyond.id == T::FromRaw(IQDetail::minRaw),
			(prefix + "Mtpa id beyond the range is held at the limit and limited").c_str(), __LINE__);
	} else {
		double formulaBeyond = -60.0 - std::sqrt(5200.0);
		FocCheck::Expect(!beyond.limited, (prefix + "Mtpa id beyond the range is not limited for a float").c_str(), __LINE__);
		FocCheck::Report((prefix + "Mtpa id beyond the range is the formula's value for a float").c_str(),
			std::fabs(FocCheck::ToDouble(beyond.id) - formulaBeyond), 2.0 * eps * (60.0 + 40.0), __LINE__);
	}
}


// A loop with the Mtpa option, the q reference set, and the duties and the readout of one tick.
template<RealType T>
void MtpaTickLoop(T iqReference, Foc::LoopOut<T>& out, bool& limited) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().Mtpa(0.1, 0.02, 0.03)
			.SinePwm();
	}>;
	Drive drive;
	drive.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), iqReference).SetPhaseCurrents(T(0), T(0)).Resolve();
	out = drive.Get();
	limited = drive.MtpaLimited();
}


// A loop with the current loop and no Mtpa, given the d and q references: the duties of one tick.
template<RealType T>
Foc::LoopOut<T> PlainLoopDuties(T idReference, T iqReference) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().SinePwm();
	}>;
	Drive drive;
	drive.SetMechanicalAngle(T(0)).SetCurrentReference(idReference, iqReference).SetPhaseCurrents(T(0), T(0)).Resolve();
	return drive.Get();
}


template<RealType T>
bool SameDuties(const Foc::LoopOut<T>& a, const Foc::LoopOut<T>& b) {
	return a.duty[0] == b.duty[0] && a.duty[1] == b.duty[1] && a.duty[2] == b.duty[2];
}


template<RealType T>
void MtpaLoopChecks(const char* label) {
	std::string prefix = std::string(label) + ": ";

	// c = 5 (psi 0.1, Ld 0.02, Lq 0.03). At iq = 12 the formula gives id = 5 - 13 = -8, exact in both types, so the plain loop given
	// id = -8 holds the same references and gives the same duties.
	Foc::LoopOut<T> mtpaLarge;
	bool largeLimited = false;
	MtpaTickLoop<T>(FocCheck::FromDouble<T>(12.0), mtpaLarge, largeLimited);
	Foc::LoopOut<T> plainLarge = PlainLoopDuties<T>(FocCheck::FromDouble<T>(-8.0), FocCheck::FromDouble<T>(12.0));
	FocCheck::Expect(SameDuties<T>(mtpaLarge, plainLarge), (prefix + "Mtpa at iq 12 gives the duties of the formula's id -8").c_str(),
		__LINE__);
	FocCheck::Expect(!largeLimited, (prefix + "Mtpa at iq 12 is not limited").c_str(), __LINE__);

	// iq = 3: the id is the value of MtpaCurrent (the formula, checked above), and the loop's duties are those of the plain loop given it.
	T currentFive = Foc::RoundOnce<T>(5.0);
	T iqThree = FocCheck::FromDouble<T>(3.0);
	T idThree = Foc::MtpaCurrent<T>(currentFive, true, iqThree).id;
	Foc::LoopOut<T> mtpaThree;
	bool threeLimited = false;
	MtpaTickLoop<T>(iqThree, mtpaThree, threeLimited);
	Foc::LoopOut<T> plainThree = PlainLoopDuties<T>(idThree, iqThree);
	FocCheck::Expect(SameDuties<T>(mtpaThree, plainThree), (prefix + "Mtpa with iq 3 gives the duties of the plain loop given its id").c_str(),
		__LINE__);
}


// A loop whose id goes beyond the range: the readout is true for an IQ and false for a float, and it is cleared by a stopped tick.
template<RealType T>
void MtpaLimitedChecks(const char* label) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>().Mtpa(-1.2, 0.02, 0.03)
			.SinePwm();
	}>;
	Drive drive;
	// c = -1.2 / (2 * 0.01) = -60 A. At iq 40 the id is -60 - 72.1 = -132.1 A.
	drive.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), FocCheck::FromDouble<T>(40.0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	if constexpr (IQType<T>) {
		FocCheck::Expect(drive.MtpaLimited(), (std::string(label) + ": Mtpa readout is true beyond the range").c_str(), __LINE__);
	} else {
		FocCheck::Expect(!drive.MtpaLimited(), (std::string(label) + ": Mtpa readout is false inside the range of a float").c_str(), __LINE__);
	}
	drive.Stop().SetMechanicalAngle(T(0)).Resolve();
	FocCheck::Expect(!drive.MtpaLimited(), (std::string(label) + ": Mtpa readout is false after a stopped tick").c_str(), __LINE__);
	drive.Start();

	if constexpr (!IQType<T>) {
		drive.SetCurrentReference(T(0), std::numeric_limits<T>::quiet_NaN()).SetMechanicalAngle(T(0)).Resolve();
		FocCheck::Expect(!drive.MtpaLimited(), (std::string(label) + ": Mtpa readout is false after a non-finite tick").c_str(), __LINE__);
	}
}


// The Mtpa() option takes c from the Decoupling coefficients of the motor: c = crossPsi / (2 (crossD - crossQd)) = 1 A, subtract true.
// Bound 4 eps |c| (see the comment at the top).
template<RealType T>
void MtpaDecouplingChecks(const char* label) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Decoupling(motorLd, motorLq, motorPsi, sampleHz, busVolts).Mtpa().SinePwm();
	}>;
	Drive drive;
	const typename Foc::Tag::Mtpa::template Data<T, typename Drive::Config>& data = Foc::LoopAccess::ConstDataOf<Foc::Tag::Mtpa>(drive);
	double c = FocCheck::ToDouble(data.current);
	FocCheck::Report((std::string(label) + ": Mtpa() constant from Decoupling is psi / (2 (Lq - Ld))").c_str(), std::fabs(c - 1.0),
		4.0 * Epsilon<T>() * 1.0, __LINE__);
	FocCheck::Expect(data.subtract, (std::string(label) + ": Mtpa() from Decoupling subtracts for Lq > Ld").c_str(), __LINE__);

	// The three coefficients share the scale 2 pi fs / Vbus, which cancels, so Mtpa() gives the constant of Mtpa(psi, Ld, Lq). Each value
	// is rounded once from a double within a few 1e-16 of 1.0, which rounds to 1.0 in both types: the bound is 0.
	using Explicit = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Mtpa(motorPsi, motorLd, motorLq).SinePwm();
	}>;
	Explicit explicitDrive;
	const typename Foc::Tag::Mtpa::template Data<T, typename Explicit::Config>& explicitData =
		Foc::LoopAccess::ConstDataOf<Foc::Tag::Mtpa>(explicitDrive);
	FocCheck::Expect(data.current == explicitData.current,
		(std::string(label) + ": Mtpa() from Decoupling equals Mtpa(psi, Ld, Lq) for one motor").c_str(), __LINE__);
}


// A loop with Mtpa() and the field weakening: the applied references of the tick (the q reference clamped to the q bound, then the d
// reference of the formula clamped to the d bound) on a plain loop give the same duties.
template<RealType T>
void MtpaFieldWeakeningChecks(const char* label) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using WithMtpa = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Decoupling(motorLd, motorLq, motorPsi, sampleHz, busVolts).Mtpa().FieldWeakening().SinePwm();
	}>;
	using Plain = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Decoupling(motorLd, motorLq, motorPsi, sampleHz, busVolts).FieldWeakening().SinePwm();
	}>;
	WithMtpa withMtpa;
	Plain plain;
	withMtpa.SetVoltageLimit(0.1f);
	plain.SetVoltageLimit(0.1f);

	// Tick 1 at rest: the first tick has no speed, so no bound applies and the d reference is the formula's value from iq 0.
	withMtpa.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	plain.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();

	// Tick 2: the speed is 0.01 turns (0.0025 mechanical at 4 pole pairs). The q reference of 3 A is far outside the limit.
	T mechanical = FocCheck::FromDouble<T>(0.0025);
	T iqRequested = FocCheck::FromDouble<T>(3.0);
	withMtpa.SetMechanicalAngle(mechanical).SetCurrentReference(T(0), iqRequested).SetPhaseCurrents(T(0), T(0)).Resolve();

	// The bounds come from the motor constants here, not from the loop: the test forms the same coefficients and limit, and the same speed.
	const double eps = Epsilon<T>();
	const double twoPi = 2.0 * pi;
	T limit = FocCheck::FromDouble<T>(0.1);
	T speed = FocCheck::FromDouble<T>(0.01);
	T crossD = Foc::RoundOnce<T>(twoPi * sampleHz * motorLq / busVolts);
	T crossQd = Foc::RoundOnce<T>(twoPi * sampleHz * motorLd / busVolts);
	T crossPsi = Foc::RoundOnce<T>(twoPi * sampleHz * motorPsi / busVolts);
	Foc::FieldWeakeningConstants<T> constants = Foc::MakeFieldWeakeningConstants<T>(crossD, crossQd, crossPsi);
	Foc::FieldWeakeningBounds<T> bounds = Foc::FieldWeakeningLimit<T>(constants, limit, speed, iqRequested);
	const double crossDv = FocCheck::ToDouble(crossD);
	const double crossQdv = FocCheck::ToDouble(crossQd);
	const double crossPsiv = FocCheck::ToDouble(crossPsi);
	const double radius = FocCheck::ToDouble(limit) / FocCheck::ToDouble(speed);

	// The closed forms: iq = M / crossD = 0.2546 A, and the d bound collapses to the centre -crossPsi / crossQd = -1 A (the radius
	// R = sqrt(M^2 - (crossD iq)^2) is zero at the bound). Bounds, derived before the run:
	//   - the q bound: expected * 0.5 eps crossD + eps (the reciprocal's rounding), as in the field weakening case;
	//   - the d ends: the rounding of the q bound and of the product gives |M^2 - C^2| <= 2 M delta with delta = 0.5 eps (M crossD + crossD + 1),
	//     C = crossD iq, so R <= sqrt(2 M delta) and the end is R / crossQd from the centre. The centre adds its rounding (0.5 crossPsi + 1) eps.
	//     For M = 10 this is 6.2e-4 A: the radius is a square root near the tangent point, so the d end is sensitive to the q bound's rounding.
	const double expectedQ = radius / crossDv;
	const double qBound = expectedQ * (0.5 * eps * crossDv) + eps;
	const double expectedCentre = -crossPsiv / crossQdv;
	const double delta = 0.5 * eps * (radius * crossDv + crossDv + 1.0);
	const double endBound = std::sqrt(2.0 * radius * delta) / crossQdv + (0.5 * crossPsiv + 1.0) * eps;
	FocCheck::Expect(bounds.iqBound && bounds.idBound, (std::string(label) + ": the q and the d bound of the tick apply").c_str(), __LINE__);
	FocCheck::Report((std::string(label) + ": q bound is M / crossD").c_str(), std::fabs(FocCheck::ToDouble(bounds.iqLimit) - expectedQ),
		qBound, __LINE__);
	FocCheck::Report((std::string(label) + ": d bound low end is the centre").c_str(),
		std::fabs(FocCheck::ToDouble(bounds.idLow) - expectedCentre), endBound, __LINE__);
	FocCheck::Report((std::string(label) + ": d bound high end is the centre").c_str(),
		std::fabs(FocCheck::ToDouble(bounds.idHigh) - expectedCentre), endBound, __LINE__);

	// The applied references, the q reference clamped to the q bound and then the Mtpa reference at that q (c = 1 A, subtract for Lq > Ld)
	// clamped to the d bound, against the closed forms of the loop's constant.
	const typename Foc::Tag::Mtpa::template Data<T, typename WithMtpa::Config>& mtpa = Foc::LoopAccess::ConstDataOf<Foc::Tag::Mtpa>(withMtpa);
	FocCheck::Expect(mtpa.current == Foc::RoundOnce<T>(1.0) && mtpa.subtract, (std::string(label) + ": the Mtpa constant is 1 A").c_str(), __LINE__);
	T iqApplied = iqRequested;
	Foc::FieldWeakeningClampQ<T>(bounds, iqApplied);
	T idFormula = Foc::MtpaCurrent<T>(Foc::RoundOnce<T>(1.0), true, iqApplied).id;
	T idApplied = idFormula;
	bool limited = Foc::FieldWeakeningApply<T>(bounds, idApplied, iqApplied);
	FocCheck::Expect(limited && iqApplied != iqRequested && idApplied != idFormula,
		(std::string(label) + ": the q and the d bound both act on the tick").c_str(), __LINE__);
	FocCheck::Report((std::string(label) + ": the applied q reference is the q bound").c_str(),
		std::fabs(FocCheck::ToDouble(iqApplied) - expectedQ), qBound, __LINE__);
	FocCheck::Report((std::string(label) + ": the applied d reference is the centre").c_str(),
		std::fabs(FocCheck::ToDouble(idApplied) - expectedCentre), endBound, __LINE__);
	FocCheck::Expect(withMtpa.VoltageLimited(), (std::string(label) + ": the loop reads VoltageLimited on that tick").c_str(), __LINE__);

	plain.SetMechanicalAngle(mechanical).SetCurrentReference(idApplied, iqApplied).SetPhaseCurrents(T(0), T(0)).Resolve();
	FocCheck::Expect(SameDuties<T>(withMtpa.Get(), plain.Get()),
		(std::string(label) + ": the Mtpa loop gives the duties of its applied references").c_str(), __LINE__);
}


// The field weakening bounds of one motor, against the ellipse: the scale of the ratio and the tolerance of the boundary.
struct FieldWeakeningScale {
	double kQ = 0.0;
	double kD = 0.0;
	double kPsi = 0.0;
	double radius = 0.0;
};


template<RealType T>
double FieldWeakeningRatio(const FieldWeakeningScale& scale, T id, T iq) {
	double a = scale.kQ * FocCheck::ToDouble(id) + scale.kPsi;
	double b = scale.kD * FocCheck::ToDouble(iq);
	return std::sqrt(a * a + b * b) / scale.radius;
}


// One reference against the bounds of the tick: the limited flag, and either the voltage on the ellipse or the references unchanged.
template<RealType T>
void FieldWeakeningCheck(
	const char* label,
	const char* name,
	const Foc::FieldWeakeningConstants<T>& constants,
	T limit,
	T speed,
	T id,
	T iq,
	bool expectLimited,
	const FieldWeakeningScale& scale,
	double tol) {
	Foc::FieldWeakeningBounds<T> bounds = Foc::FieldWeakeningLimit<T>(constants, limit, speed, iq);
	T idOut = id;
	T iqOut = iq;
	bool limited = Foc::FieldWeakeningApply<T>(bounds, idOut, iqOut);
	std::string prefix = std::string(label) + ": " + name;
	FocCheck::Expect(limited == expectLimited, (prefix + ", limited flag").c_str(), __LINE__);
	if (expectLimited) {
		FocCheck::Report((prefix + ", voltage on the ellipse").c_str(), std::fabs(FieldWeakeningRatio<T>(scale, idOut, iqOut) - 1.0), tol,
			__LINE__);
	} else {
		FocCheck::Expect(idOut == id && iqOut == iq, (prefix + ", references unchanged").c_str(), __LINE__);
	}
}


template<RealType T>
void FieldWeakeningCase(const char* label) {
	const double eps = Epsilon<T>();
	const double twoPi = 2.0 * pi;
	T crossD = Foc::RoundOnce<T>(twoPi * sampleHz * motorLq / busVolts);
	T crossQd = Foc::RoundOnce<T>(twoPi * sampleHz * motorLd / busVolts);
	T crossPsi = Foc::RoundOnce<T>(twoPi * sampleHz * motorPsi / busVolts);
	Foc::FieldWeakeningConstants<T> constants = Foc::MakeFieldWeakeningConstants<T>(crossD, crossQd, crossPsi);

	T limit = FocCheck::FromDouble<T>(0.1);
	T speed = FocCheck::FromDouble<T>(0.01);
	FieldWeakeningScale scale;
	scale.radius = FocCheck::ToDouble(limit) / FocCheck::ToDouble(speed);
	scale.kQ = FocCheck::ToDouble(crossQd);
	scale.kD = FocCheck::ToDouble(crossD);
	scale.kPsi = FocCheck::ToDouble(crossPsi);
	double tol = 16.0 * eps * (1.0 + (scale.kQ + scale.kPsi + scale.radius) / scale.radius);

	FieldWeakeningCheck<T>(label, "inside the ellipse", constants, limit, speed, FocCheck::FromDouble<T>(-0.9), T(0), false, scale, tol);
	FieldWeakeningCheck<T>(label, "d above the bound", constants, limit, speed, FocCheck::FromDouble<T>(0.0), T(0), true, scale, tol);
	FieldWeakeningCheck<T>(label, "d below the bound", constants, limit, speed, FocCheck::FromDouble<T>(-5.0), T(0), true, scale, tol);
	FieldWeakeningCheck<T>(label, "q above the limit", constants, limit, speed, FocCheck::FromDouble<T>(-1.0),
		FocCheck::FromDouble<T>(1.0), true, scale, tol);
	FieldWeakeningCheck<T>(label, "q below the limit", constants, limit, speed, FocCheck::FromDouble<T>(-1.0),
		FocCheck::FromDouble<T>(-2.0), true, scale, tol);

	Foc::FieldWeakeningBounds<T> imaginary = Foc::FieldWeakeningLimit<T>(constants, limit, speed, FocCheck::FromDouble<T>(1.0));
	FocCheck::Expect(imaginary.idBound && imaginary.idLow <= imaginary.idHigh, (std::string(label) + ": no NaN bound beyond the q limit").c_str(),
		__LINE__);

	Foc::FieldWeakeningBounds<T> zero = Foc::FieldWeakeningLimit<T>(constants, limit, T(0), T(0));
	FocCheck::Expect(!zero.iqBound && !zero.idBound, (std::string(label) + ": zero speed gives no bounds").c_str(), __LINE__);
	T idZeroSpeed = FocCheck::FromDouble<T>(5.0);
	T iqZeroSpeed = FocCheck::FromDouble<T>(5.0);
	bool zeroSpeedLimited = Foc::FieldWeakeningApply<T>(zero, idZeroSpeed, iqZeroSpeed);
	FocCheck::Expect(!zeroSpeedLimited && idZeroSpeed == FocCheck::FromDouble<T>(5.0) && iqZeroSpeed == FocCheck::FromDouble<T>(5.0),
		(std::string(label) + ": zero speed leaves the references unchanged").c_str(), __LINE__);

	Foc::FieldWeakeningBounds<T> forward = Foc::FieldWeakeningLimit<T>(constants, limit, speed, T(0));
	Foc::FieldWeakeningBounds<T> backward = Foc::FieldWeakeningLimit<T>(constants, limit, -speed, T(0));
	FocCheck::Expect(forward.idLow == backward.idLow && forward.idHigh == backward.idHigh && forward.iqBound == backward.iqBound,
		(std::string(label) + ": the bounds do not depend on the sign of the speed").c_str(), __LINE__);

	Foc::FieldWeakeningBounds<T> zeroLimit = Foc::FieldWeakeningLimit<T>(constants, T(0), speed, T(0));
	T idZero = T(0);
	T iqZero = FocCheck::FromDouble<T>(0.5);
	bool clampedZero = Foc::FieldWeakeningApply<T>(zeroLimit, idZero, iqZero);
	FocCheck::Expect(clampedZero && iqZero == T(0), (std::string(label) + ": limit 0 clamps the q reference to 0").c_str(), __LINE__);

	if constexpr (IQType<T>) {
		// The speed 5e-4 turns (raw 8389) gives M = L / s = 200 A, beyond the IQ range (128). The q bound M / crossD and the d bound
		// centre -+ M / crossQd, about the centre -crossPsi / crossQd = -1 A, are both formed from wide quantities and both apply.
		// Bounds, derived from the tick's arithmetic before the run. The q bound is the raw quotient L_raw invD_raw / s_raw, where invD_raw
		// is 1 / crossD rounded once to Q24: its relative error is at most 0.5 LSB / invD_raw = 0.5 eps crossD (crossD = 39.27, so 1.17e-6
		// relative), and the quotient rounds by 0.5 LSB. The bound is expected * 0.5 eps crossD + eps: expected = 5.093 A gives 5.96e-6 +
		// 0.06e-6 = 6.0e-6. The d bound has the reciprocal rounding of invQd on its radius: the half width M invQd has an error of M 0.5 eps
		// (100 eps for M = 200), the centre -crossPsi invQd has crossPsi 0.5 eps (13.1 eps) and its own rounding 0.5 eps, and the half width
		// rounds by 0.5 eps. Each end is within (0.5 M + 0.5 crossPsi + 1) eps = 114 eps = 6.8e-6 of its expected value.
		T speedSmall = FocCheck::FromDouble<T>(5e-4);
		Foc::FieldWeakeningBounds<T> wide = Foc::FieldWeakeningLimit<T>(constants, limit, speedSmall, T(0));
		double radiusSmall = FocCheck::ToDouble(limit) / FocCheck::ToDouble(speedSmall);
		double expectedQ = radiusSmall / scale.kD;
		FocCheck::Expect(wide.iqBound, (std::string(label) + ": the q bound applies beyond the range of the radius").c_str(), __LINE__);
		double reciprocalBound = expectedQ * (0.5 * eps * scale.kD) + eps;
		FocCheck::Report((std::string(label) + ": q bound M / crossD beyond the d range").c_str(),
			std::fabs(FocCheck::ToDouble(wide.iqLimit) - expectedQ), reciprocalBound, __LINE__);
		FocCheck::Expect(wide.idBound, (std::string(label) + ": the d bound of that radius is formed from wide quantities").c_str(), __LINE__);
		double expectedCentre = -scale.kPsi / scale.kQ;
		double expectedHalf = radiusSmall / scale.kQ;
		double dBound = (0.5 * radiusSmall + 0.5 * scale.kPsi + 1.0) * eps;
		FocCheck::Report((std::string(label) + ": d bound low end at centre - M / crossQd").c_str(),
			std::fabs(FocCheck::ToDouble(wide.idLow) - (expectedCentre - expectedHalf)), dBound, __LINE__);
		FocCheck::Report((std::string(label) + ": d bound high end at centre + M / crossQd").c_str(),
			std::fabs(FocCheck::ToDouble(wide.idHigh) - (expectedCentre + expectedHalf)), dBound, __LINE__);
	}
}


// A loop with the Decoupling and FieldWeakening options. The speed is 0.01 turns per tick (the mechanical step 0.0025 at 4 pole pairs).
template<RealType T>
void FieldWeakeningLoopChecks(const char* label) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Decoupling(motorLd, motorLq, motorPsi, sampleHz, busVolts).FieldWeakening().SinePwm();
	}>;
	Drive drive;

	FocCheck::Expect(drive.SetVoltageLimit(0.5f) == ResultStatus::ok, (std::string(label) + ": limit 0.5 is accepted").c_str(), __LINE__);
	FocCheck::Expect(drive.SetVoltageLimit(0.6f) == ResultStatus::outOfRange,
		(std::string(label) + ": a limit above the sine PWM range is outOfRange").c_str(), __LINE__);
	FocCheck::Expect(Foc::LoopAccess::ConstDataOf<Foc::Tag::FieldWeakening>(drive).limit == FocCheck::FromDouble<T>(0.5),
		(std::string(label) + ": the refused limit keeps 0.5").c_str(), __LINE__);
	FocCheck::Expect(drive.SetVoltageLimit(-1.0f) == ResultStatus::invalidParameter,
		(std::string(label) + ": a negative limit is invalidParameter").c_str(), __LINE__);
	FocCheck::Expect(drive.SetVoltageLimit(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter,
		(std::string(label) + ": a NaN limit is invalidParameter").c_str(), __LINE__);
	FocCheck::Expect(drive.SetVoltageLimit(std::numeric_limits<float>::infinity()) == ResultStatus::outOfRange,
		(std::string(label) + ": an infinite limit is outOfRange").c_str(), __LINE__);

	for (int tick = 0; tick < 5; tick++) {
		double mechanical = 0.0025 * static_cast<double>(tick);
		drive.SetMechanicalAngle(FocCheck::FromDouble<T>(mechanical)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	}
	FocCheck::Expect(!drive.VoltageLimited(), (std::string(label) + ": limit 0.5 at zero references is not limited").c_str(), __LINE__);

	FocCheck::Expect(drive.SetVoltageLimit(0.0f) == ResultStatus::ok, (std::string(label) + ": limit 0 is accepted").c_str(), __LINE__);
	drive.SetMechanicalAngle(FocCheck::FromDouble<T>(0.0125)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	FocCheck::Expect(drive.VoltageLimited(), (std::string(label) + ": limit 0 at a speed is limited").c_str(), __LINE__);

	drive.Stop().SetMechanicalAngle(FocCheck::FromDouble<T>(0.015)).Resolve();
	FocCheck::Expect(!drive.VoltageLimited(), (std::string(label) + ": a stopped tick clears the limited readout").c_str(), __LINE__);
	drive.Start();
}


// A non-finite tick between two finite ones (float; an IQ has no NaN). The tick at 0.25 turns after the NaN tick has no speed: the
// previous angle of the tick before the NaN is dropped, so no bound applies and the decoupling adds no term, and the duties are 0.5
// exactly (a term 0.25 (crossQd 0 + crossPsi) = 6.5 would saturate the voltage). The limited flag reads false after the non-finite tick.
void NonFiniteGapChecks() {
	using T = float;
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Decoupling(motorLd, motorLq, motorPsi, sampleHz, busVolts).FieldWeakening().SinePwm();
	}>;
	// The limited flag: a tick at speed 0.01 turns with iq 3 A is limited, and the non-finite tick after it reads false.
	Drive limitedDrive;
	limitedDrive.SetVoltageLimit(0.1f);
	limitedDrive.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	limitedDrive.SetMechanicalAngle(0.0025f).SetCurrentReference(T(0), T(3.0f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	FocCheck::Expect(limitedDrive.VoltageLimited(), "float: a finite tick at speed 0.01 turns is limited before the gap", __LINE__);
	limitedDrive.SetCurrentReference(T(0), std::numeric_limits<T>::quiet_NaN()).SetMechanicalAngle(0.0025f).Resolve();
	FocCheck::Expect(!limitedDrive.VoltageLimited(), "float: VoltageLimited reads false after a non-finite tick", __LINE__);

	// The gap with no controller history: the ticks before the NaN stay at zero speed with zero references, so the controllers hold
	// zero. The angle the last finite tick stored is 0; if the NaN tick did not drop it, the tick at 0.25 turns would have speed 0.25,
	// be limited, and get a decoupling term of 0.25 crossPsi = 6.5.
	Drive gapDrive;
	gapDrive.SetVoltageLimit(0.1f);
	gapDrive.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	gapDrive.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	gapDrive.SetCurrentReference(T(0), std::numeric_limits<T>::quiet_NaN()).SetMechanicalAngle(0.0025f).Resolve();
	gapDrive.SetMechanicalAngle(0.0625f).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	Foc::LoopOut<T> next = gapDrive.Get();
	FocCheck::Expect(!gapDrive.VoltageLimited(), "float: the first finite tick after a non-finite tick is not limited", __LINE__);
	FocCheck::Expect(next.duty[0] == T(0.5) && next.duty[1] == T(0.5) && next.duty[2] == T(0.5),
		"float: the first finite tick after a non-finite tick has no decoupling term", __LINE__);

	using MtpaPid = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using MtpaLoop = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<MtpaPid, MtpaPid>().Mtpa(-1.2, 0.02, 0.03)
			.SinePwm();
	}>;
	MtpaLoop mtpaDrive;
	mtpaDrive.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), T(40.0f)).SetPhaseCurrents(T(0), T(0)).Resolve();
	mtpaDrive.SetCurrentReference(T(0), std::numeric_limits<T>::quiet_NaN()).SetMechanicalAngle(T(0)).Resolve();
	FocCheck::Expect(!mtpaDrive.MtpaLimited(), "float: MtpaLimited reads false after a non-finite tick", __LINE__);
}


// A motor whose centre -psi / Ld is -2500 A, beyond the IQ<24> range, while its reciprocals (19.1 and 23.9 per A) are in range: the
// Decoupling coefficients are accepted, and the centre is held wide. With the limit 0.1 at the speed 0.02 turns, M = L / s = 5 A: the
// q bound M / crossD = 95.49 A applies, and the d bound, centre -+ M / crossQd, lies beyond the range on both sides, so it is left off.
// Bound of the q bound, derived before the run as in the case above: expected * 0.5 eps crossD + eps. The reference iq 120 A is inside the
// range and above the bound, so the q bound acts and the d reference is not changed.
void WideCentreChecks() {
	using T = IQ<24, 64>;
	const double eps = Epsilon<T>();
	const double twoPi = 2.0 * pi;
	T crossD = Foc::RoundOnce<T>(twoPi * 20000.0 * 1e-5 / busVolts);
	T crossQd = Foc::RoundOnce<T>(twoPi * 20000.0 * 8e-6 / busVolts);
	T crossPsi = Foc::RoundOnce<T>(twoPi * 20000.0 * 0.02 / busVolts);
	Foc::FieldWeakeningConstants<T> constants = Foc::MakeFieldWeakeningConstants<T>(crossD, crossQd, crossPsi);
	FocCheck::Expect(constants.centre < static_cast<int64>(IQDetail::minRaw), "IQ24: the centre -2500 is held wide, beyond the range", __LINE__);

	T limit = FocCheck::FromDouble<T>(0.1);
	T speed = FocCheck::FromDouble<T>(0.02);
	Foc::FieldWeakeningBounds<T> bounds = Foc::FieldWeakeningLimit<T>(constants, limit, speed, FocCheck::FromDouble<T>(120.0));
	double expectedQ = (FocCheck::ToDouble(limit) / FocCheck::ToDouble(speed)) / FocCheck::ToDouble(crossD);
	FocCheck::Expect(bounds.iqBound, "IQ24: the q bound M / crossD applies with the centre beyond the range", __LINE__);
	double reciprocalBound = expectedQ * (0.5 * eps * FocCheck::ToDouble(crossD)) + eps;
	FocCheck::Report("IQ24: q bound M / crossD with the centre beyond the range", std::fabs(FocCheck::ToDouble(bounds.iqLimit) - expectedQ),
		reciprocalBound, __LINE__);
	FocCheck::Expect(!bounds.idBound, "IQ24: the d bound is left off when its ends are beyond the range", __LINE__);

	T id = T(0);
	T iq = FocCheck::FromDouble<T>(120.0);
	bool limited = Foc::FieldWeakeningApply<T>(bounds, id, iq);
	FocCheck::Expect(limited && iq == bounds.iqLimit && id == T(0), "IQ24: the q reference is clamped and the d reference kept", __LINE__);

	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Decoupling(8e-6, 1e-5, 0.02, 20000.0, 24.0).FieldWeakening().SinePwm();
	}>;
	Drive drive;
	FocCheck::Expect(drive.SetVoltageLimit(0.1f) == ResultStatus::ok, "IQ24: the loop with the wide centre accepts the limit 0.1", __LINE__);
	drive.SetMechanicalAngle(T(0)).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	drive.SetMechanicalAngle(FocCheck::FromDouble<T>(0.005)).SetCurrentReference(T(0), FocCheck::FromDouble<T>(120.0))
		.SetPhaseCurrents(T(0), T(0)).Resolve();
	FocCheck::Expect(drive.VoltageLimited(), "IQ24: the loop reads VoltageLimited for the q bound at the wide centre", __LINE__);
}


// The limit of the space vector modulator: its linear range is 1/sqrt3 (0.57735), so 0.577 is accepted and 0.58 is refused.
template<RealType T>
void SpaceVectorLimitChecks(const char* label) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Decoupling(motorLd, motorLq, motorPsi, sampleHz, busVolts).FieldWeakening().SpaceVector();
	}>;
	Drive drive;
	FocCheck::Expect(drive.SetVoltageLimit(0.577f) == ResultStatus::ok, (std::string(label) + ": limit 0.577 is accepted").c_str(), __LINE__);
	FocCheck::Expect(drive.SetVoltageLimit(0.58f) == ResultStatus::outOfRange,
		(std::string(label) + ": limit 0.58 is above the space vector range").c_str(), __LINE__);
	double limit = FocCheck::ToDouble(Foc::LoopAccess::ConstDataOf<Foc::Tag::FieldWeakening>(drive).limit);
	FocCheck::Report((std::string(label) + ": the refused limit keeps 0.577").c_str(), std::fabs(limit - 0.577), Epsilon<T>(), __LINE__);
}


// A shaft steady at 0.25 electrical turns with zero references. The first tick after build, and the first tick after Stop and Start,
// have no speed: no bound applies and the decoupling adds no term, so the duties are 0.5 exactly.
template<RealType T>
void FieldWeakeningFirstTickChecks(const char* label) {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<T>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
	}>;
	using Drive = Foc::Loop<+[] {
		return Foc::LoopBuilder<T>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<PidController, PidController>()
			.Decoupling(motorLd, motorLq, motorPsi, sampleHz, busVolts).FieldWeakening().SinePwm();
	}>;
	Drive drive;
	drive.SetVoltageLimit(0.1f);
	const T steady = FocCheck::FromDouble<T>(0.0625);

	drive.SetMechanicalAngle(steady).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	FocCheck::Expect(!drive.VoltageLimited(), (std::string(label) + ": the first tick at a steady shaft is not limited").c_str(), __LINE__);
	Foc::LoopOut<T> first = drive.Get();
	FocCheck::Expect(first.duty[0] == T(0.5) && first.duty[1] == T(0.5) && first.duty[2] == T(0.5),
		(std::string(label) + ": the first tick has no decoupling term (duties 0.5)").c_str(), __LINE__);

	drive.SetMechanicalAngle(steady).Resolve();
	FocCheck::Expect(!drive.VoltageLimited(), (std::string(label) + ": the second tick at a steady shaft is not limited").c_str(), __LINE__);

	drive.Stop();
	drive.Start();
	drive.SetMechanicalAngle(steady).SetCurrentReference(T(0), T(0)).SetPhaseCurrents(T(0), T(0)).Resolve();
	Foc::LoopOut<T> restarted = drive.Get();
	FocCheck::Expect(!drive.VoltageLimited() && restarted.duty[0] == T(0.5) && restarted.duty[1] == T(0.5) && restarted.duty[2] == T(0.5),
		(std::string(label) + ": the first tick after Stop and Start has no speed").c_str(), __LINE__);
}

}


int main() {
	MtpaScanChecks();
	MtpaTickChecks<float>("float");
	MtpaTickChecks<IQ<24, 64>>("IQ24 table 64");
	MtpaLoopChecks<float>("float");
	MtpaLoopChecks<IQ<24, 64>>("IQ24 table 64");
	MtpaLimitedChecks<float>("float");
	MtpaLimitedChecks<IQ<24, 64>>("IQ24 table 64");
	MtpaDecouplingChecks<float>("float");
	MtpaDecouplingChecks<IQ<24, 64>>("IQ24 table 64");
	MtpaFieldWeakeningChecks<float>("float");
	MtpaFieldWeakeningChecks<IQ<24, 64>>("IQ24 table 64");

	FieldWeakeningCase<float>("float");
	FieldWeakeningCase<IQ<24, 64>>("IQ24 table 64");
	FieldWeakeningLoopChecks<float>("float");
	FieldWeakeningLoopChecks<IQ<24, 64>>("IQ24 table 64");
	SpaceVectorLimitChecks<float>("float");
	SpaceVectorLimitChecks<IQ<24, 64>>("IQ24 table 64");
	FieldWeakeningFirstTickChecks<float>("float");
	FieldWeakeningFirstTickChecks<IQ<24, 64>>("IQ24 table 64");
	WideCentreChecks();
	NonFiniteGapChecks();

	return FocCheck::Finish();
}
