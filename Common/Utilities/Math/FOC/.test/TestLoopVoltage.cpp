#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <random>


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

	return FOCCheck::Finish();
}
