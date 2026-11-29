#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <numbers>
#include <random>


// Host checks for the space vector modulator (SpaceVector) against the common-mode form in double. The voltage path is VoltageMode,
// so (vd, vq) = (0, u) and the stationary voltages are alpha = -u sin theta and beta = u cos theta, with theta the electrical
// angle (4 pole pairs). The phases are a = alpha, b = -alpha/2 + sqrt3/2 beta, c = -alpha/2 - sqrt3/2 beta, the common mode is the
// mean of the largest and the smallest, and each duty is 0.5 + (phase - common mode).
//
// Bounds, counted. Float: the mechanical angle and the command are quantized in the test, and the electrical angle (the product
// by 4 and the wrap) is exact. The argument 2 pi theta rounds by up to 4.8e-7 radian (the constant and the product), so each
// sine or cosine moves by at most 4.8e-7 from the argument, and the float sine of Trig.h adds its own 9.5e-8 (the derived bound
// of Trig.h), so 5.8e-7 in all; the LibraryTrig path has the library's error instead. A phase moves by at most |u| (sin + cos)
// error, with |u| <= 1/sqrt3, 0.577 x 1.16e-6 = 6.7e-7. A duty is 0.5 + a phase minus the common mode, a linear map of the phases with a
// row sum of at most 2 in absolute value, so the arithmetic error is at most 2 x 6.7e-7 = 1.34e-6. The roundings of the products,
// the sums and the mean (about six, each at most 6e-8 for a value below 1) add 3.6e-7. Total 1.7e-6, and the bound is 2e-6.
// IQ<24, 64>: the table is 1 LSB (6e-8), so a sine moves by 2 LSB (1.2e-7) with the rounded argument; the same map gives
// 2 x 0.577 x 2 x 1.2e-7 = 2.8e-7 and the roundings add 6 x 0.5 LSB = 1.8e-7. Total 4.6e-7, and the bound is 1e-6.
// The linear limit is checked for a command at 1/sqrt3 minus 1e-3, where the duty margin is 8.7e-4, far above the error: the
// duties must lie in [0, 1]. Beyond the limit the loop output is the formula clamped to [0, 1], with the same bounds.


namespace {

constexpr double pi = std::numbers::pi;
constexpr int samples = 200;
constexpr unsigned int seed = 20261129u;
constexpr int polePairs = 4;
constexpr double linearLimit = 0.5773502691896258; // 1 / sqrt3


// The common-mode duties in double for the mechanical angle in turns and the command u (vd = 0, vq = u).
void SpaceVectorDuties(double mechanicalTurns, double u, double duties[3]) {
	double theta = mechanicalTurns * 2.0 * pi * polePairs;
	double alpha = -u * std::sin(theta);
	double beta = u * std::cos(theta);
	double phases[3] = {
		alpha,
		-alpha / 2.0 + (std::sqrt(3.0) / 2.0) * beta,
		-alpha / 2.0 - (std::sqrt(3.0) / 2.0) * beta
	};
	double largest = std::fmax(std::fmax(phases[0], phases[1]), phases[2]);
	double smallest = std::fmin(std::fmin(phases[0], phases[1]), phases[2]);
	double common = (largest + smallest) / 2.0;

	for (int phase = 0; phase < 3; phase++) {
		duties[phase] = 0.5 + (phases[phase] - common);
	}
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
		SpaceVectorDuties(mechanical, u, reference);
		for (int phase = 0; phase < 3; phase++) {
			maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - reference[phase]));
		}
	}

	char label[96];
	std::snprintf(label, sizeof label, "SpaceVector against the common-mode formula %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}


// Up to the linear limit the duties stay in [0, 1]. The command is 1/sqrt3 minus 1e-3, so the margin of the peak duty (0.866 of
// the amplitude) is 8.7e-4, far above the error of the arithmetic.
template<typename T, typename LoopType>
void LinearChecks(const char* name) {
	std::mt19937 engine(seed + 1u);
	std::uniform_real_distribution<double> angleDistribution(0.0, 1.0);
	std::uniform_real_distribution<double> commandDistribution(-(linearLimit - 1e-3), linearLimit - 1e-3);
	LoopType loop;
	bool inRange = true;

	for (int k = 0; k < samples; k++) {
		double mechanical = FOCCheck::Quantized<T>(angleDistribution(engine));
		double u = FOCCheck::Quantized<T>(commandDistribution(engine));
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(mechanical)).SetCommand(FOCCheck::FromDouble<T>(u)).Resolve();
		FOC::LoopOut<T> out = loop.Get();

		for (T duty : out.duty) {
			inRange = inRange && duty >= T(0) && duty <= T(1);
		}
	}

	char label[96];
	std::snprintf(label, sizeof label, "duties stay in [0, 1] up to the linear limit %s", name);
	FOCCheck::Expect(inRange, label, __LINE__);
}


// Past the linear limit (command 0.8) the peak phase duty reaches 0.5 + 0.866 x 0.8 = 1.19, so the unclamped formula leaves [0, 1].
// The loop output is that formula clamped to [0, 1], within the formula bound.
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
		SpaceVectorDuties(mechanical, command, reference);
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


int main() {
	using FloatLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(polePairs).VoltageMode().SpaceVector();
	}>;
	using LibraryLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(polePairs).LibraryTrig().VoltageMode().SpaceVector();
	}>;
	using IqLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(polePairs).VoltageMode().SpaceVector();
	}>;

	FormulaChecks<float, FloatLoop>("float", 2e-6);
	FormulaChecks<float, LibraryLoop>("float LibraryTrig", 2e-6);
	FormulaChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 1e-6);

	LinearChecks<float, FloatLoop>("float");
	LinearChecks<IQ<24, 64>, IqLoop>("IQ24 table 64");

	ClampChecks<float, FloatLoop>("float", 2e-6);
	ClampChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 1e-6);

	return FOCCheck::Finish();
}
