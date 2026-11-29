#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>
#include <type_traits>


// Host checks for the bus compensation (BusCompensation) with the sine PWM. The nominal bus is 24 V. Each duty is 0.5 + v s, where
// v is the phase voltage of the sine PWM (VoltageMode with vq = u, so alpha = -u sin theta and beta = u cos theta) and s is the
// scale nominal / measured. The reference is that formula in double. The scale given to the reference is the measured value
// quantized to the number type, and the nominal divided by it, quantized the same way as the loop's quotient, so the scale's own
// rounding is not part of the error.
//
// Bounds, counted. Float: the sine PWM arithmetic is at most 3.3e-7 (TestLoopVoltage), and the scale is 2 at the lowest measured
// voltage (12 V), so it is at most 6.6e-7. The product (v s, at most 0.5 in magnitude) and the sum with 0.5 round by at most
// 3e-8 each (half an ulp below 1). Total 7.2e-7, and the bound is 1e-6. IQ<24, 64>: the sine PWM is at most 1.5e-7, so 3e-7 at a
// scale of 2; the product and the sum round by half an LSB (3e-8 each). Total 3.6e-7, and the bound is 5e-7.
// The command is within 0.25, so each duty stays in [0, 1] at a scale of 2 and the loop's clamp does not act.
// The refusals of the setter are checked on the value and on the scale kept: a value that is not positive, or not finite, gives
// invalidParameter, and a ratio that does not fit the number type gives outOfRange. A refused value keeps the previous scale.


namespace {

constexpr double pi = std::numbers::pi;
constexpr int samples = 200;
constexpr unsigned int seed = 20261130u;
constexpr int polePairs = 4;
constexpr double nominalVolts = 24.0;


// The sine PWM duties in double, each scaled about 0.5 by s, for the mechanical angle in turns and the command u (vd = 0, vq = u).
void ScaledSinePwmDuties(double mechanicalTurns, double u, double scale, double duties[3]) {
	double theta = mechanicalTurns * 2.0 * pi * polePairs;
	double alpha = -u * std::sin(theta);
	double beta = u * std::cos(theta);
	double phases[3] = {
		alpha,
		-alpha / 2.0 + (std::sqrt(3.0) / 2.0) * beta,
		-alpha / 2.0 - (std::sqrt(3.0) / 2.0) * beta
	};

	for (int phase = 0; phase < 3; phase++) {
		duties[phase] = 0.5 + (phases[phase] * scale);
	}
}


// The worst error of the loop's duties against the scaled formula, over 200 samples from a fixed seed.
template<typename T, typename LoopType>
double ScaledError(LoopType& loop, double scale) {
	std::mt19937 engine(seed);
	std::uniform_real_distribution<double> angleDistribution(0.0, 1.0);
	std::uniform_real_distribution<double> commandDistribution(-0.25, 0.25);
	double maxError = 0;

	for (int k = 0; k < samples; k++) {
		double mechanical = FOCCheck::Quantized<T>(angleDistribution(engine));
		double u = FOCCheck::Quantized<T>(commandDistribution(engine));
		loop.SetMechanicalAngle(FOCCheck::FromDouble<T>(mechanical)).SetCommand(FOCCheck::FromDouble<T>(u)).Resolve();
		FOC::LoopOut<T> out = loop.Get();

		double reference[3];
		ScaledSinePwmDuties(mechanical, u, scale, reference);
		for (int phase = 0; phase < 3; phase++) {
			maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(out.duty[phase]) - reference[phase]));
		}
	}

	return maxError;
}


// The duties scale with nominal / measured, for four measured voltages: below, at and above the nominal one.
template<typename T, typename LoopType>
void ScaleChecks(const char* name, double bound) {
	const double voltages[4] = {12.0, 18.0, 24.0, 30.0};
	double worst = 0;

	for (double volts : voltages) {
		LoopType loop;
		T measured = FOCCheck::FromDouble<T>(volts);
		bool accepted = loop.SetBusVoltage(measured) == ResultStatus::ok;
		char label[96];
		std::snprintf(label, sizeof label, "measured %g V accepted %s", volts, name);
		FOCCheck::Expect(accepted, label, __LINE__);

		double scale = FOCCheck::Quantized<T>(nominalVolts / FOCCheck::ToDouble(measured));
		worst = std::fmax(worst, ScaledError<T, LoopType>(loop, scale));
	}

	char label[96];
	std::snprintf(label, sizeof label, "duties scale with nominal over measured, 12 to 30 V %s", name);
	FOCCheck::Report(label, worst, bound, __LINE__);
}


// A refused value keeps the previous scale (2, at 12 V), and the refusal codes are invalidParameter and outOfRange. Then Reset
// returns the scale to 1.
template<typename T, typename LoopType>
void RefusalChecks(const char* name, double bound) {
	LoopType loop;
	loop.SetBusVoltage(FOCCheck::FromDouble<T>(12.0));

	char label[96];
	bool zeroRefused = loop.SetBusVoltage(T(0)) == ResultStatus::invalidParameter;
	std::snprintf(label, sizeof label, "zero measured voltage is invalidParameter %s", name);
	FOCCheck::Expect(zeroRefused, label, __LINE__);

	bool negativeRefused = loop.SetBusVoltage(FOCCheck::FromDouble<T>(-12.0)) == ResultStatus::invalidParameter;
	std::snprintf(label, sizeof label, "negative measured voltage is invalidParameter %s", name);
	FOCCheck::Expect(negativeRefused, label, __LINE__);

	if constexpr (std::is_floating_point_v<T>) {
		const T nan = std::numeric_limits<T>::quiet_NaN();
		const T infinite = std::numeric_limits<T>::infinity();
		bool nanRefused = loop.SetBusVoltage(nan) == ResultStatus::invalidParameter;
		std::snprintf(label, sizeof label, "NaN measured voltage is invalidParameter %s", name);
		FOCCheck::Expect(nanRefused, label, __LINE__);
		bool infiniteRefused = loop.SetBusVoltage(infinite) == ResultStatus::invalidParameter;
		std::snprintf(label, sizeof label, "infinite measured voltage is invalidParameter %s", name);
		FOCCheck::Expect(infiniteRefused, label, __LINE__);

		// 24 / 1e-38 is beyond the largest float, so the ratio is infinite.
		bool ratioRefused = loop.SetBusVoltage(T(1e-38)) == ResultStatus::outOfRange;
		std::snprintf(label, sizeof label, "ratio beyond the float range is outOfRange %s", name);
		FOCCheck::Expect(ratioRefused, label, __LINE__);
	} else {
		// IQ<24, 64> holds ratios up to 128: 24 / 0.1 = 240 saturates.
		bool ratioRefused = loop.SetBusVoltage(FOCCheck::FromDouble<T>(0.1)) == ResultStatus::outOfRange;
		std::snprintf(label, sizeof label, "ratio beyond the IQ range is outOfRange %s", name);
		FOCCheck::Expect(ratioRefused, label, __LINE__);
	}

	std::snprintf(label, sizeof label, "refused values keep the scale of 2 %s", name);
	FOCCheck::Report(label, ScaledError<T, LoopType>(loop, 2.0), bound, __LINE__);

	loop.Reset();
	std::snprintf(label, sizeof label, "Reset returns the scale to 1 %s", name);
	FOCCheck::Report(label, ScaledError<T, LoopType>(loop, 1.0), bound, __LINE__);
}

}


int main() {
	using FloatLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(polePairs).VoltageMode().SinePwm().BusCompensation(24.0f);
	}>;
	using IqLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(polePairs).VoltageMode().SinePwm().BusCompensation(24.0f);
	}>;

	ScaleChecks<float, FloatLoop>("float", 1e-6);
	ScaleChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 5e-7);

	RefusalChecks<float, FloatLoop>("float", 1e-6);
	RefusalChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 5e-7);

	return FOCCheck::Finish();
}
