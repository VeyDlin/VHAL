#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <limits>
#include <random>
#include <type_traits>


// Host checks for the voltage path and the sine modulator against the owner's voltage-mode formula, which is written here in
// double (the owner's file is not copied). For an amplitude A (in percent of the bus) and a shift of +90 degrees for A >= 0 or
// -90 degrees for A < 0, the owner computes the phase angle theta = electrical degrees + shift, and the duties
//   Va = (|A| cos(theta) / 2 + 50) / 100, Vb = the same with theta - 120 degrees, Vc = the same with theta + 120 degrees.
// The command here is u per unit of the bus with A = 200 u, so each duty is 0.5 + u cos(theta_phase), the sine PWM of the loop.
// The 200 samples come from a fixed seed (20261128) and the mechanical angle is taken in the number type before the reference
// uses it, so the error is the arithmetic of the loop alone.
// Bounds: float 1e-6 (also with FastTrig, whose error is the same order), IQ<24, 64> 5e-7.


namespace {

constexpr double pi = 3.14159265358979323846;
constexpr int samples = 200;
constexpr unsigned int seed = 20261128u;
constexpr int polePairs = 4;


// The owner's formula in double, for the mechanical angle in turns and the command u.
void OwnerDuties(double mechanicalTurns, double u, double duties[3]) {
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
void OwnerChecks(const char* name, double bound) {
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
		OwnerDuties(mechanical, u, reference);
		for (int phase = 0; phase < 3; phase++) {
			maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - reference[phase]));
		}
	}

	char label[96];
	std::snprintf(label, sizeof label, "VoltageMode and SinePwm against the owner's formula %s", name);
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


// Duties of the command up to 0.5, over a turn in 3000 steps: each in [0, 1].
template<typename T, typename LoopType>
void RangeChecks(const char* name) {
	LoopType loop;
	bool inRange = true;

	for (int k = 0; k < 3000; k++) {
		double mechanical = FOCCheck::Quantized<T>(static_cast<double>(k) / 3000.0);
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(mechanical)).SetCommand(FOCCheck::FromDouble<T>(0.5)).Resolve();
		FOC::LoopOut<T> out = loop.Get();
		for (T duty : out.duty) {
			inRange = inRange && FOCCheck::ToDouble(duty) >= 0.0 && FOCCheck::ToDouble(duty) <= 1.0;
		}
	}

	char label[96];
	std::snprintf(label, sizeof label, "duties in [0, 1] for a command of 0.5 %s", name);
	FOCCheck::Expect(inRange, label, __LINE__);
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
	double expected = 0.5 + 0.86602540378443864676 * 0.25;
	std::snprintf(label, sizeof label, "finite tick after non-finite inputs resumes %s", name);
	FOCCheck::Report(label, std::fabs(static_cast<double>(out.duty[1]) - expected), bound, __LINE__);
}


int main() {
	using FloatLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(polePairs).VoltageMode().SinePwm();
	}>;
	using FastLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(polePairs).FastTrig().VoltageMode().SinePwm();
	}>;
	using IqLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(polePairs).VoltageMode().SinePwm();
	}>;

	OwnerChecks<float, FloatLoop>("float", 1e-6);
	OwnerChecks<float, FastLoop>("float FastTrig", 1e-6);
	OwnerChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 5e-7);

	MirrorChecks<float, FloatLoop>("float", 1e-6);
	MirrorChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 5e-7);

	RangeChecks<float, FloatLoop>("float");
	RangeChecks<IQ<24, 64>, IqLoop>("IQ24 table 64");

	NonFiniteChecks<float>("float");
	NonFiniteChecks<double>("double");

	return FOCCheck::Finish();
}
