#include "FOCCheck.h"
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Result/ResultStatus.h>
#include <cmath>
#include <limits>
#include <random>
#include <type_traits>


// Host checks for the phase current sensing (CurrentSense, two shunts) against the amplitude-invariant Clarke transformation in
// double: the corrected currents are (raw - offset) gain for each phase, alpha = a and beta = (a + 2b) / sqrt3.
//
// Bounds, counted, for raw currents up to 2 in magnitude. Float without offset and gain: the constant 1 / sqrt3 is rounded by half
// an ulp (3e-8) and multiplied by a + 2b, at most 6 in magnitude (3e-8 x 6 = 1.8e-7); the sum a + 2b rounds by half an ulp at 6
// (2.4e-7), scaled by 0.577 (1.4e-7); the product rounds by half an ulp at beta, at most 3.5 (1.2e-7). Total 4.4e-7. With an offset
// of 0.05 for a, -0.03 for b, a gain of 1.5 for a and 0.8 for b, the phases are at most 3.1 and 1.6 in magnitude: the difference
// rounds by half an ulp at 2.05 (1.2e-7) and the gain product by half an ulp at 3.1 (1.2e-7), so each phase moves by at most 2.4e-7,
// and beta by 0.577 x (2.4e-7 + 2 x 2.4e-7) = 4.2e-7. The Clarke roundings at the larger values add about 4.5e-7. Total about 9e-7,
// and the bound is 2e-6. IQ<24, 64>: each step rounds by half an LSB (3e-8); a phase moves by at most 1.25 LSB (7.5e-8), beta by
// 0.577 x 3 x 7.5e-8 = 1.3e-7, and the sum, the constant (half an LSB times 6 at most) and the product add about 2.6e-7 more. Total
// about 4e-7, and the bound is 1e-6.
// A raw current that is NaN gives the zero vector for that tick (float): every duty is 0.5. A refused offset (NaN) keeps the
// previous offset, and Reset zeroes the raw and the stationary currents but keeps the offset and the gain.


namespace {

constexpr int samples = 200;
constexpr unsigned int seed = 20261201u;
constexpr int polePairs = 4;
constexpr double amplitude = 2.0;


// The stationary currents of the corrected phases, in double.
void ClarkeReference(double rawA, double rawB, double offsetA, double offsetB, double gainA, double gainB, double& alpha, double& beta) {
	double a = (rawA - offsetA) * gainA;
	double b = (rawB - offsetB) * gainB;
	alpha = a;
	beta = (a + 2.0 * b) / std::sqrt(3.0);
}


// The worst error of alpha and beta over 200 samples, for the offsets and gains the loop holds.
template<typename T, typename LoopType>
double ClarkeError(LoopType& loop, double offsetA, double offsetB, double gainA, double gainB) {
	std::mt19937 engine(seed);
	std::uniform_real_distribution<double> distribution(-amplitude, amplitude);
	double maxError = 0;

	for (int k = 0; k < samples; k++) {
		double rawA = FOCCheck::Quantized<T>(distribution(engine));
		double rawB = FOCCheck::Quantized<T>(distribution(engine));
		loop.SetPhaseCurrents(FOCCheck::FromDouble<T>(rawA), FOCCheck::FromDouble<T>(rawB)).Resolve();

		FOC::Tag::CurrentSense::Data<T, typename LoopType::Config>& data =
			FOC::LoopAccess::template DataOf<FOC::Tag::CurrentSense>(loop);
		double alpha = 0;
		double beta = 0;
		ClarkeReference(rawA, rawB, offsetA, offsetB, gainA, gainB, alpha, beta);
		maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(data.alpha) - alpha));
		maxError = std::fmax(maxError, std::fabs(FOCCheck::ToDouble(data.beta) - beta));
	}

	return maxError;
}


template<typename T, typename LoopType>
void ClarkeChecks(const char* name, double bound) {
	LoopType loop;
	double plain = ClarkeError<T, LoopType>(loop, 0.0, 0.0, 1.0, 1.0);
	char label[96];
	std::snprintf(label, sizeof label, "Clarke of the phase currents, two shunts %s", name);
	FOCCheck::Report(label, plain, bound, __LINE__);

	T offsetA = FOCCheck::FromDouble<T>(0.05);
	T offsetB = FOCCheck::FromDouble<T>(-0.03);
	T gainA = FOCCheck::FromDouble<T>(1.5);
	T gainB = FOCCheck::FromDouble<T>(0.8);
	bool accepted = loop.SetCurrentOffset(offsetA, offsetB) == ResultStatus::ok && loop.SetCurrentGain(gainA, gainB) == ResultStatus::ok;
	std::snprintf(label, sizeof label, "offset and gain accepted %s", name);
	FOCCheck::Expect(accepted, label, __LINE__);

	double corrected = ClarkeError<T, LoopType>(loop, FOCCheck::ToDouble(offsetA), FOCCheck::ToDouble(offsetB),
		FOCCheck::ToDouble(gainA), FOCCheck::ToDouble(gainB));
	std::snprintf(label, sizeof label, "Clarke with the offset and the gain of each phase %s", name);
	FOCCheck::Report(label, corrected, bound, __LINE__);
}


// A refused offset keeps the previous one, and Reset keeps the offset and the gain while it zeroes the currents.
template<typename T, typename LoopType>
void RunTimeChecks(const char* name) {
	LoopType loop;
	const double offset = FOCCheck::ToDouble(FOCCheck::FromDouble<T>(0.05));
	loop.SetCurrentOffset(FOCCheck::FromDouble<T>(0.05), FOCCheck::FromDouble<T>(-0.03));

	char label[96];
	if constexpr (std::is_floating_point_v<T>) {
		const T nan = std::numeric_limits<T>::quiet_NaN();
		bool refused = loop.SetCurrentOffset(nan, T(0)) == ResultStatus::invalidParameter;
		std::snprintf(label, sizeof label, "NaN offset is invalidParameter %s", name);
		FOCCheck::Expect(refused, label, __LINE__);

		FOC::Tag::CurrentSense::Data<T, typename LoopType::Config>& data =
			FOC::LoopAccess::template DataOf<FOC::Tag::CurrentSense>(loop);
		std::snprintf(label, sizeof label, "refused offset keeps the previous value %s", name);
		FOCCheck::Expect(FOCCheck::ToDouble(data.offsetA) == offset, label, __LINE__);

		// A NaN raw current gives the zero vector for the tick, and the next finite tick resumes.
		loop.SetPhaseCurrents(nan, T(0)).Resolve();
		FOC::LoopOut<T> out = loop.Get();
		bool zeroVector = true;
		for (T duty : out.duty) {
			zeroVector = zeroVector && duty == T(0.5);
		}
		std::snprintf(label, sizeof label, "NaN phase current gives the zero vector %s", name);
		FOCCheck::Expect(zeroVector, label, __LINE__);
	}

	loop.SetPhaseCurrents(FOCCheck::FromDouble<T>(1.0), FOCCheck::FromDouble<T>(0.5)).Resolve();
	loop.Reset();
	FOC::Tag::CurrentSense::Data<T, typename LoopType::Config>& data =
		FOC::LoopAccess::template DataOf<FOC::Tag::CurrentSense>(loop);
	bool cleared = FOCCheck::ToDouble(data.alpha) == 0.0 && FOCCheck::ToDouble(data.beta) == 0.0
		&& FOCCheck::ToDouble(data.phaseA) == 0.0;
	std::snprintf(label, sizeof label, "Reset zeroes the currents %s", name);
	FOCCheck::Expect(cleared, label, __LINE__);
	std::snprintf(label, sizeof label, "Reset keeps the offset %s", name);
	FOCCheck::Expect(FOCCheck::ToDouble(data.offsetA) == offset, label, __LINE__);
}

}


// The corrected current is formed from the wide product, so a difference beyond the range of IQ<24, 64> (|value| < 128) is exact
// when the gain brings it back: (100 - (-100)) x 0.5 = 100. The product of the saturating forms would clip the difference to 128 first.
template<typename LoopType>
void WideDifferenceCheck() {
	LoopType loop;
	loop.SetCurrentOffset(FOCCheck::FromDouble<IQ<24, 64>>(-100.0), IQ<24, 64>(0));
	loop.SetCurrentGain(FOCCheck::FromDouble<IQ<24, 64>>(0.5), FOCCheck::FromDouble<IQ<24, 64>>(0.5));
	loop.SetPhaseCurrents(FOCCheck::FromDouble<IQ<24, 64>>(100.0), IQ<24, 64>(0)).Resolve();

	FOC::Tag::CurrentSense::Data<IQ<24, 64>, typename LoopType::Config>& data =
		FOC::LoopAccess::template DataOf<FOC::Tag::CurrentSense>(loop);
	FOCCheck::Report("wide difference beyond the range, IQ24 table 64: alpha is 100", std::fabs(FOCCheck::ToDouble(data.alpha) - 100.0),
		1e-6, __LINE__);
}


int main() {
	using FloatLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<float>().AbsoluteSensor(polePairs).VoltageMode().SinePwm().CurrentSense();
	}>;
	using IqLoop = FOC::Loop<+[] {
		return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(polePairs).VoltageMode().SinePwm().CurrentSense();
	}>;

	ClarkeChecks<float, FloatLoop>("float", 2e-6);
	ClarkeChecks<IQ<24, 64>, IqLoop>("IQ24 table 64", 1e-6);

	RunTimeChecks<float, FloatLoop>("float");
	RunTimeChecks<IQ<24, 64>, IqLoop>("IQ24 table 64");

	WideDifferenceCheck<IqLoop>();

	return FOCCheck::Finish();
}
