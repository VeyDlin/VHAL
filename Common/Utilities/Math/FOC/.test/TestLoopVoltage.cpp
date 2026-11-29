#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>
#include <type_traits>


// Host checks for the voltage path and the sine modulator against a voltage-mode sine PWM computed in double from the electrical angle.
// The reference takes an amplitude A in percent of the bus and a shift of +90 degrees for A >= 0 or -90 degrees for A < 0, so the
// phase angle is theta = electrical degrees + shift, and the duties are
//   Va = (|A| cos(theta) / 2 + 50) / 100, Vb = the same with theta - 120 degrees, Vc = the same with theta + 120 degrees.
// The command here is u per unit of the bus with A = 200 u, so each duty is 0.5 + u cos(theta_phase), the sine PWM of the loop.
// The 200 samples come from a fixed seed (20261128) and the mechanical angle is taken in the number type before the reference
// uses it, so the error is the arithmetic of the loop alone.
// Bounds, counted. Float: the mechanical angle is quantized in the test, and the product by 4 pole pairs is exact; the argument 2 pi
// theta rounds by up to 4.8e-7 radian (the constant and the product), and the duty moves by at most |command| (0.5) times that,
// 2.4e-7; the library sine and the duty sums add about 1e-7. Total 3.3e-7, and the bound is 1e-6, within four times. The float loop
// takes the sine of Trig.h, whose error (8.5e-8 at float) replaces the library's; the LibraryTrig loop keeps the library. IQ<24, 64>: the table is 1 LSB, and the products and sums
// round by half an LSB, so about 2.5 LSB (1.5e-7) against a bound of 5e-7, within four times. Mirror check: the sum of two duties
// (the command and its negative) is 1, so its error is twice the duty error, bounded by the same counts.


namespace {

constexpr double pi = std::numbers::pi;
constexpr int samples = 200;
constexpr unsigned int seed = 20261128u;
constexpr int polePairs = 4;


// The sine PWM formula in double, for the mechanical angle in turns and the command u.
void SinePwmDuties(double mechanicalTurns, double u, double duties[3]) {
	double amplitude = 200.0 * u;
	double shift = amplitude < 0 ? -90.0 : 90.0;
	double electricalDegrees = mechanicalTurns * 360.0 * polePairs + shift;
	double theta = electricalDegrees * pi / 180.0;
	double absAmplitude = std::fabs(amplitude);

	duties[0] = (absAmplitude * std::cos(theta) / 2.0 + 50.0) / 100.0;
	duties[1] = (absAmplitude * std::cos(theta - 2.0 * pi / 3.0) / 2.0 + 50.0) / 100.0;
	duties[2] = (absAmplitude * std::cos(theta + 2.0 * pi / 3.0) / 2.0 + 50.0) / 100.0;
}


template<typename T, typename LoopType>
void FormulaChecks(const char* name, double bound) {
	std::mt19937 engine(seed);
	std::uniform_real_distribution<double> angleDistribution(0.0, 1.0);
	std::uniform_real_distribution<double> commandDistribution(-0.5, 0.5);
	LoopType loop;
	double maxError = 0;

	for (int k = 0; k < samples; k++) {
		double mechanical = FOCCheck::Quantized<T>(angleDistribution(engine));
		double u = FOCCheck::Quantized<T>(commandDistribution(engine));
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(mechanical)).SetCommand(FOCCheck::FromDouble<T>(u)).Resolve();
		FOC::LoopOut<T> out = loop.Get();

		double reference[3];
		SinePwmDuties(mechanical, u, reference);
		for (int phase = 0; phase < 3; phase++) {
			maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - reference[phase]));
		}
	}

	char label[96];
	std::snprintf(label, sizeof label, "VoltageMode and SinePwm against the sine PWM formula %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// The command and its negative: the vector turns by 180 degrees, so each duty mirrors about 0.5 (exact in exact arithmetic).
template<typename T, typename LoopType>
void MirrorChecks(const char* name, double bound) {
	std::mt19937 engine(seed + 1u);
	std::uniform_real_distribution<double> angleDistribution(0.0, 1.0);
	std::uniform_real_distribution<double> commandDistribution(0.0, 0.5);
	LoopType loop;
	double maxError = 0;

	for (int k = 0; k < samples; k++) {
		double mechanical = FOCCheck::Quantized<T>(angleDistribution(engine));
		double u = FOCCheck::Quantized<T>(commandDistribution(engine));
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(mechanical)).SetCommand(FOCCheck::FromDouble<T>(u)).Resolve();
		FOC::LoopOut<T> positive = loop.Get();
		loop.SetCommand(FOCCheck::FromDouble<T>(-u)).Resolve();
		FOC::LoopOut<T> negative = loop.Get();

		for (int phase = 0; phase < 3; phase++) {
			double sum = FOCCheck::ToDouble(positive.duty[phase]) + FOCCheck::ToDouble(negative.duty[phase]);
			maxError = std::fmax(maxError, std::fabs(sum - 1.0));
		}
	}

	char label[96];
	std::snprintf(label, sizeof label, "command and its negative mirror the duties about 0.5 %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// A command past the linear limit, 0.8: the modulator's duty, 0.5 + 0.8 cos theta, leaves [0, 1] at some angles (it reaches 1.3). The
// loop's output is that duty clamped to [0, 1], so the check is the sine PWM formula in double, clamped, against the loop's output in
// the formula-check bound. The check also requires that the unclamped formula leaves [0, 1] somewhere, so the clamp is shown to act.
// Bound: the same count as the formula check (its arithmetic is the same): float 1e-6, IQ24 5e-7.
template<typename T, typename LoopType>
void ClampChecks(const char* name, double bound) {
	LoopType loop;
	const double command = FOCCheck::Quantized<T>(0.8);
	double maxError = 0;
	bool unclampedLeaves = false;

	for (int k = 0; k < 3000; k++) {
		double mechanical = FOCCheck::Quantized<T>(static_cast<double>(k) / 3000.0);
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(mechanical)).SetCommand(FOCCheck::FromDouble<T>(command)).Resolve();
		FOC::LoopOut<T> out = loop.Get();

		double reference[3];
		SinePwmDuties(mechanical, command, reference);
		for (int phase = 0; phase < 3; phase++) {
			unclampedLeaves = unclampedLeaves || reference[phase] > 1.0 || reference[phase] < 0.0;
			double clamped = std::fmin(1.0, std::fmax(0.0, reference[phase]));
			maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - clamped));
		}
	}

	char label[96];
	std::snprintf(label, sizeof label, "clamp of duties past the linear limit %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
	std::snprintf(label, sizeof label, "unclamped duties leave [0, 1] at command 0.8 %s", name);
	FOCCheck::Expect(unclampedLeaves, label, __LINE__);
}

}


// A NaN or an infinite mechanical angle, or command, outputs the zero vector: each duty is 0.5 for that tick. The setters accept
// the value and stay chainable. The next finite tick gives the closed form of duty b at angle 0 and command 0.25, 0.5 + sqrt3/2 *
// 0.25. Bound: three roundings (the constant, the product and the sum) of a value below 1, each at most half an ulp of the value
// 0.6 (float: 2^-25 = 3e-8, so 9e-8 in all; double: 2^-54 = 5.6e-17, so 1.7e-16). The bounds are 1e-7 and 1e-15.
template<typename T>
void NonFiniteChecks(const char* name) {
	using Loop = FOC::Loop<+[] {
		return FOC::LoopBuilder<T>().AbsoluteSensor(4).VoltageMode().SinePwm();
	}>;

	const T nan = std::numeric_limits<T>::quiet_NaN();
	const T infinite = std::numeric_limits<T>::infinity();
	const T quarter = T(0.25);
	const double bound = std::is_same_v<T, float> ? 1e-7 : 1e-15;

	Loop loop;
	bool zeroAfterNaNAngle = true;
	bool zeroAfterInfiniteAngle = true;
	bool zeroAfterNaNCommand = true;
	bool zeroAfterInfiniteCommand = true;

	loop.SetMechanicalAngle(nan).SetCommand(quarter).Resolve();
	FOC::LoopOut<T> out = loop.Get();
	for (T duty : out.duty) {
		zeroAfterNaNAngle = zeroAfterNaNAngle && duty == T(0.5);
	}
	loop.SetMechanicalAngle(infinite).SetCommand(quarter).Resolve();
	out = loop.Get();
	for (T duty : out.duty) {
		zeroAfterInfiniteAngle = zeroAfterInfiniteAngle && duty == T(0.5);
	}
	loop.SetMechanicalAngle(T(0)).SetCommand(nan).Resolve();
	out = loop.Get();
	for (T duty : out.duty) {
		zeroAfterNaNCommand = zeroAfterNaNCommand && duty == T(0.5);
	}
	loop.SetMechanicalAngle(T(0)).SetCommand(-infinite).Resolve();
	out = loop.Get();
	for (T duty : out.duty) {
		zeroAfterInfiniteCommand = zeroAfterInfiniteCommand && duty == T(0.5);
	}

	char label[96];
	std::snprintf(label, sizeof label, "NaN angle gives the zero vector %s", name);
	FOCCheck::Expect(zeroAfterNaNAngle, label, __LINE__);
	std::snprintf(label, sizeof label, "infinite angle gives the zero vector %s", name);
	FOCCheck::Expect(zeroAfterInfiniteAngle, label, __LINE__);
	std::snprintf(label, sizeof label, "NaN command gives the zero vector %s", name);
	FOCCheck::Expect(zeroAfterNaNCommand, label, __LINE__);
	std::snprintf(label, sizeof label, "infinite command gives the zero vector %s", name);
	FOCCheck::Expect(zeroAfterInfiniteCommand, label, __LINE__);

	loop.SetMechanicalAngle(T(0)).SetCommand(quarter).Resolve();
	out = loop.Get();
	double expected = 0.5 + std::numbers::sqrt3 / 2 * 0.25;
	std::snprintf(label, sizeof label, "finite tick after non-finite inputs resumes %s", name);
	FOCCheck::Report(label, std::fabs(static_cast<double>(out.duty[1]) - expected), bound, __LINE__);
}


int main() {
	using FloatLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(polePairs).VoltageMode().SinePwm();
	}>;
	using LibraryLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(polePairs).LibraryTrig().VoltageMode().SinePwm();
	}>;
	using IqLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(polePairs).VoltageMode().SinePwm();
	}>;

	FormulaChecks<float, FloatLoop>("float", 1e-6);
	FormulaChecks<float, LibraryLoop>("float LibraryTrig", 1e-6);
	FormulaChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 5e-7);

	MirrorChecks<float, FloatLoop>("float", 1e-6);
	MirrorChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 5e-7);

	ClampChecks<float, FloatLoop>("float", 1e-6);
	ClampChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 5e-7);

	NonFiniteChecks<float>("float");
	NonFiniteChecks<double>("double");

	return FOCCheck::Finish();
}
