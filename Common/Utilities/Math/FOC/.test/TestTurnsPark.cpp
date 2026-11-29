#include "FOCCheck.h"
#include <Utilities/Math/FOC/ParkTransformation.h>
#include <Utilities/Math/IQMath/IQTrig.h>
#include <cmath>
#include <cstdint>
#include <numbers>


// Host checks for the Park transformation on turns. The references are the formulas in double, with the angle converted to
// radians (2 pi theta) only inside the test. The bounds are those of the Park sweep in TestFOCTransforms.cpp for each number
// type. Bounds, counted: the output is alpha cos + beta sin, with |alpha| + |beta| at most 2.2 (the sweep's inputs). IQ: the table is
// 1 LSB, the products and the sums round by half an LSB, so about 3.5 LSB times the inputs' sum: 2.1e-7 at Q24, 3.3e-6 at Q20 and
// 5.3e-5 at Q16, against the bounds 5e-7, 5e-6 and 1e-4 (1.5 to 2.4 times the count).
// Float, forward, counted: the angle 2 pi theta has an error of at most 4.1e-7 rad (the float constant 2 pi is 1.75e-7 low, and the
// product with theta rounds by half an ulp of values in [4, 8), 2.4e-7). Its effect is the derivative |alpha| + |beta|, whose largest
// value over the sweep is 1.62, so 6.6e-7. The float sine and cosine are within 9.5e-8 of the exact values (the derived bound of
// Trig.h), scaled by |alpha| + |beta| <= 1.62: 1.5e-7. The two products and the sum round by half an ulp each: 1.8e-7. Total 9.9e-7.
// Float, inverse, counted: the inputs are the quantized d and q, which the reference takes exact, so the input rounding adds 1.2e-7.
// The sensitivity of the inverse is |d| + |q| = sqrt2 |(alpha, beta)|, at most sqrt2 * 1.30 = 1.84, so the angle term is 7.5e-7; the
// sine and cosine terms (9.5e-8 each, scaled by |d| and |q| up to 1.3) add 2.5e-7; the two products and the sum add 1.8e-7. Total
// 1.30e-6, which is the float bound of the Park sweep (it was 1.2e-6 with the sine and cosine at 6e-8). The sweep's largest measured
// error is 5.2e-7.
// The float bound of the one-turn identity (1e-6) counts the rounding of turns + 1 (half an ulp of [1, 2): 3.8e-7 rad with 2 pi), the
// constant's 1.75e-7, and the two products' 2.4e-7 each: 8.7e-7 rad, times the sensitivity 0.9 of the check's inputs (0.6, -0.3),
// 7.8e-7; the sine and cosine of the two angles (9.5e-8 each, scaled by 0.9, for both evaluations) add 1.7e-7 and the sums 0.4e-7:
// 9.9e-7, within 1e-6.
// Two identities are checked on top of the formulas: an angle one turn ahead gives the same output (exactly for IQ,
// where the raw value wraps in the 32-bit phase; within the float rounding for float), and the binary table of SinPhase with
// 64 entries is within one LSB of the sine in double for IQ<24>, the bound of the IQTrig comment.


namespace {

constexpr double pi = std::numbers::pi;
constexpr int sweepSteps = 720;


template<typename T>
void ParkTurnsChecks(const char* name, double bound) {
	double maxForward = 0;
	double maxInverse = 0;

	for (int k = 0; k < sweepSteps; k++) {
		double turns = FOCCheck::Quantized<T>(static_cast<double>(k) / sweepSteps);
		double radians = 2 * pi * turns;
		double alpha = FOCCheck::Quantized<T>(1.1 * std::cos(3 * radians) - 0.2);
		double beta = FOCCheck::Quantized<T>(0.9 * std::sin(3 * radians));

		ParkTransformation<T> park;
		typename ParkTransformation<T>::Axis axis{FOCCheck::FromDouble<T>(alpha), FOCCheck::FromDouble<T>(beta), FOCCheck::FromDouble<T>(turns)};
		park.SetAxis(axis).Resolve();

		double d = alpha * std::cos(radians) + beta * std::sin(radians);
		double q = beta * std::cos(radians) - alpha * std::sin(radians);
		maxForward = std::fmax(maxForward, std::fabs(FOCCheck::ToDouble(park.GetPark().dAxis) - d));
		maxForward = std::fmax(maxForward, std::fabs(FOCCheck::ToDouble(park.GetPark().qAxis) - q));

		typename ParkTransformation<T>::Park pk{FOCCheck::FromDouble<T>(d), FOCCheck::FromDouble<T>(q), FOCCheck::FromDouble<T>(turns)};
		park.SetPark(pk).ResolveInverse();
		maxInverse = std::fmax(maxInverse, std::fabs(FOCCheck::ToDouble(park.GetAxis().alpha) - (d * std::cos(radians) - q * std::sin(radians))));
		maxInverse = std::fmax(maxInverse, std::fabs(FOCCheck::ToDouble(park.GetAxis().beta) - (d * std::sin(radians) + q * std::cos(radians))));
	}

	char label[96];
	std::snprintf(label, sizeof label, "turns Park forward %s", name);
	FOCCheck::Report(label, maxForward, bound, __LINE__);
	std::snprintf(label, sizeof label, "turns Park inverse %s", name);
	FOCCheck::Report(label, maxInverse, bound, __LINE__);
}


// An angle and the same angle one turn ahead. IQ wraps in the raw value's 32-bit phase, so the outputs must be equal raw
// values; float takes sin and cos of two arguments that differ by 2 pi, so the output differs by the rounding only.
template<typename T>
void ParkWrapChecks(const char* name, double bound) {
	double maxDifference = 0;
	bool exact = true;

	for (int k = 0; k < sweepSteps; k++) {
		double turns = FOCCheck::Quantized<T>(static_cast<double>(k) / sweepSteps);
		typename ParkTransformation<T>::Axis first{FOCCheck::FromDouble<T>(0.6), FOCCheck::FromDouble<T>(-0.3), FOCCheck::FromDouble<T>(turns)};
		typename ParkTransformation<T>::Axis second{first.alpha, first.beta, FOCCheck::FromDouble<T>(turns + 1.0)};

		ParkTransformation<T> a;
		ParkTransformation<T> b;
		a.SetAxis(first).Resolve();
		b.SetAxis(second).Resolve();

		if constexpr (IQType<T>) {
			if (a.GetPark().dAxis.raw != b.GetPark().dAxis.raw || a.GetPark().qAxis.raw != b.GetPark().qAxis.raw) {
				exact = false;
			}
		} else {
			maxDifference = std::fmax(maxDifference, std::fabs(FOCCheck::ToDouble(a.GetPark().dAxis) - FOCCheck::ToDouble(b.GetPark().dAxis)));
			maxDifference = std::fmax(maxDifference, std::fabs(FOCCheck::ToDouble(a.GetPark().qAxis) - FOCCheck::ToDouble(b.GetPark().qAxis)));
		}
	}

	char label[96];
	if constexpr (IQType<T>) {
		std::snprintf(label, sizeof label, "turns Park one turn ahead %s", name);
		FOCCheck::Expect(exact, label, __LINE__);
	} else {
		std::snprintf(label, sizeof label, "turns Park one turn ahead %s", name);
		FOCCheck::Report(label, maxDifference, bound, __LINE__);
	}
}


// SinPhase with a table of L entries against the sine in double, over 4096 phases spread over the circle. The bound is one
// LSB of Q, the accuracy that IQTrig.h states for L >= 64.
template<int Q, int L>
void SinPhaseTableChecks(double bound) {
	double maxError = 0;

	for (int k = 0; k < 4096; k++) {
		uint32_t phase = static_cast<uint32_t>(k) * 1048573u + 12345u;
		double radians = 2 * pi * static_cast<double>(phase) / 4294967296.0;
		double value = FOCCheck::ToDouble(SinPhase<Q, L>(phase));
		maxError = std::fmax(maxError, std::fabs(value - std::sin(radians)));
	}

	char label[96];
	std::snprintf(label, sizeof label, "SinPhase Q%d table %d", Q, L);
	FOCCheck::Report(label, maxError, bound, __LINE__);
}

}


int main() {
	ParkTurnsChecks<float>("float", 1.3e-6);
	ParkTurnsChecks<IQ<16>>("IQ16", 1e-4);
	ParkTurnsChecks<IQ<20>>("IQ20", 5e-6);
	ParkTurnsChecks<IQ<24>>("IQ24", 5e-7);

	ParkWrapChecks<float>("float", 1e-6);
	ParkWrapChecks<IQ<16>>("IQ16", 0.0);
	ParkWrapChecks<IQ<24>>("IQ24", 0.0);

	SinPhaseTableChecks<24, 64>(std::ldexp(1.0, -24));
	SinPhaseTableChecks<24, 256>(std::ldexp(1.0, -24));

	return FOCCheck::Finish();
}
