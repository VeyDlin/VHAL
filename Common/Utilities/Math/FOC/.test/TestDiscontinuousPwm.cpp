#include "FOCCheck.h"
#include <Utilities/Math/FOC/SpaceVectorGenerator.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <cmath>
#include <numbers>


// Discontinuous PWM against the sector method, which is written here and does not use the clamp rule. The reference vector is
// (alpha, beta) in the convention of the common mode: the phase voltages per unit of the bus are the block's phases divided by 2,
// so the vector is m = (alpha / 2, beta / 2) of magnitude M, and the linear limit is M = 1 / sqrt3, that is an amplitude of
// 2 / sqrt3 in the block's convention.
//
// The sector method: the vector lies in the sector k of 60 degrees between two active vectors, at the angles k * 60 and (k + 1) * 60
// degrees, and the dwell times are d1 = sqrt3 M sin(60 - phi) and d2 = sqrt3 M sin(phi), with phi the angle into the sector. The
// zero time d0 = 1 - d1 - d2 goes entirely to one zero vector, V0 (all phases low) or V7 (all high). A phase is high in an active
// vector when its axis is within 90 degrees of the vector's angle. Two phases keep their state through the sector. The zero vector
// is the one that holds the constant phase; of the two candidates, the one whose held phase has the larger voltage (its average less
// the mean of the three) is taken, which places the zero vector at the rail of the phase nearest its own limit. The output of each
// phase is twice its average duty less one: the common mode of the period is part of the output, as in the block.
//
// Bounds, counted for each output. Own error of phase b or c: the constant sqrt3/2 is rounded (at most half a unit of the last place,
// 2^-(Q+1), times the input |beta| <= 2/sqrt3), the product rounds by half a unit, and -alpha/2 rounds by half a unit: 1.58 LSB for
// IQ<Q>. The shift is the maximum less one, so its error (1.58 LSB, the largest phase's own error) enters every output: 3.2 LSB in
// all, the bound 3.2 * 2^-Q. For float the same count in half units of the values below 2: the constant (3e-8 times 1.155), the
// product (6e-8) and the sum (6e-8) give 1.55e-7 per phase, and the shift adds as much: 3.1e-7. A tie (the two candidates' held
// phases equal within the bound) accepts either.
namespace {

constexpr double pi = std::numbers::pi;
constexpr double sqrt3 = std::numbers::sqrt3;
constexpr double sectorWidth = pi / 3;
constexpr int sweepSteps = 3000;


// The state (0 low, 1 high) of phase x (0 a, 1 b, 2 c) in the active vector at the angle of j sectors. The phase axes are those of the
// Clarke inverse: a at 0, b at +120 and c at -120 degrees (b = -alpha/2 + sqrt3/2 beta is the projection on +120). A vector's phase
// is high when its axis is within 90 degrees of the vector.
int State(int j, int x) {
	double axis = x == 0 ? 0.0 : (x == 1 ? 2 * pi / 3 : -2 * pi / 3);
	return std::cos(j * sectorWidth - axis) > 0 ? 1 : 0;
}


// The phase voltages (per unit of the bus) of the two zero choices, from the sector method, and the magnitude of the phase each one
// holds at its rail.
void SectorPhases(double alpha, double beta, double candidate[2][3], double held[2]) {
	double mAlpha = alpha / 2;
	double mBeta = beta / 2;
	double magnitude = std::hypot(mAlpha, mBeta);
	double angle = std::atan2(mBeta, mAlpha);
	if (angle < 0) {
		angle += 2 * pi;
	}

	int sector = static_cast<int>(std::floor(angle / sectorWidth));
	if (sector > 5) {
		sector = 5;
	}
	double phi = angle - sector * sectorWidth;
	double d1 = sqrt3 * magnitude * std::sin(sectorWidth - phi);
	double d2 = sqrt3 * magnitude * std::sin(phi);
	double d0 = 1 - d1 - d2;

	// The reference phase voltages per unit of the bus, zero-sum: the vector's own phases, which the choice of zero vector reads.
	double reference[3] = {mAlpha, -mAlpha / 2 + (sqrt3 / 2) * mBeta, -mAlpha / 2 - (sqrt3 / 2) * mBeta};

	for (int zero = 0; zero < 2; zero++) {
		double average[3];
		for (int x = 0; x < 3; x++) {
			average[x] = d1 * State(sector, x) + d2 * State(sector + 1, x) + d0 * zero;
		}
		held[zero] = -1;
		for (int x = 0; x < 3; x++) {
			// The output is twice the average duty less one half: the common mode of the period is part of it, as in the block.
			candidate[zero][x] = 2 * (average[x] - 0.5);
			// A zero vector holds the phases whose state is zero in both active vectors (for zero 0) or one (for zero 1); the held
			// phase with the larger reference voltage is the one the zero vector keeps at its rail.
			if (State(sector, x) == zero && State(sector + 1, x) == zero) {
				held[zero] = std::fmax(held[zero], std::fabs(reference[x]));
			}
		}
	}
}


template<typename T>
void SectorChecks(const char* name, double bound) {
	SpaceVectorGenerator<T> svg;
	double maxError = 0;
	double maxRail = 0;

	// Amplitudes in the block's convention: the middle of the linear range, and the linear limit 2 / sqrt3.
	const double amplitudes[3] = {0.5, 1.0, 2 / sqrt3};
	for (double amplitude : amplitudes) {
		for (int k = 0; k < sweepSteps; k++) {
			double angle = 2 * pi * k / sweepSteps;
			double alpha = FOCCheck::Quantized<T>(amplitude * std::cos(angle));
			double beta = FOCCheck::Quantized<T>(amplitude * std::sin(angle));

			double candidate[2][3];
			double held[2];
			SectorPhases(alpha, beta, candidate, held);
			bool tie = std::fabs(held[0] - held[1]) <= bound;

			svg.Set(FOCCheck::FromDouble<T>(alpha), FOCCheck::FromDouble<T>(beta)).ResolveDiscontinuousPwmMode();
			double outputs[3] = {FOCCheck::ToDouble(svg.Get().phaseA), FOCCheck::ToDouble(svg.Get().phaseB), FOCCheck::ToDouble(svg.Get().phaseC)};

			double sampleError = 0;
			for (int zero = 0; zero < 2; zero++) {
				double error = 0;
				for (int x = 0; x < 3; x++) {
					error = std::fmax(error, std::fabs(outputs[x] - candidate[zero][x]));
				}
				if (zero == 0) {
					sampleError = error;
				} else if (tie) {
					sampleError = std::fmin(sampleError, error);
				} else if (held[1] > held[0]) {
					sampleError = error;
				}
			}
			maxError = std::fmax(maxError, sampleError);

			// Each sample has one phase at its rail: the held phase is at half the bus, so its block output is at 1.
			double largest = std::fmax(std::fabs(outputs[0]), std::fmax(std::fabs(outputs[1]), std::fabs(outputs[2])));
			maxRail = std::fmax(maxRail, std::fabs(largest - 1.0));
		}
	}

	char label[96];
	std::snprintf(label, sizeof label, "discontinuous PWM against the sector method %s", name);
	FOCCheck::Report(label, maxError, bound, __LINE__);
	std::snprintf(label, sizeof label, "discontinuous PWM holds one phase at the rail %s", name);
	FOCCheck::Report(label, maxRail, bound, __LINE__);
}


// Beyond the linear limit the output leaves [-1, 1]: the spread of the phases exceeds 2 (the limit is where the spread is 2).
template<typename T>
void BeyondLimitChecks(const char* name) {
	SpaceVectorGenerator<T> svg;
	double largest = 0;
	for (int k = 0; k < sweepSteps; k++) {
		double angle = 2 * pi * k / sweepSteps;
		svg.Set(FOCCheck::FromDouble<T>(1.25 * std::cos(angle)), FOCCheck::FromDouble<T>(1.25 * std::sin(angle)))
			.ResolveDiscontinuousPwmMode();
		largest = std::fmax(largest, std::fmax(std::fabs(FOCCheck::ToDouble(svg.Get().phaseA)),
			std::fmax(std::fabs(FOCCheck::ToDouble(svg.Get().phaseB)), std::fabs(FOCCheck::ToDouble(svg.Get().phaseC)))));
	}

	char label[96];
	std::snprintf(label, sizeof label, "discontinuous PWM leaves [-1, 1] beyond 2/sqrt3 %s", name);
	FOCCheck::Expect(largest > 1.0, label, __LINE__);
}

}


int main() {
	SectorChecks<float>("float", 3.1e-7);
	SectorChecks<IQ<16>>("IQ16", 3.2 * std::ldexp(1.0, -16));
	SectorChecks<IQ<20>>("IQ20", 3.2 * std::ldexp(1.0, -20));
	SectorChecks<IQ<24>>("IQ24", 3.2 * std::ldexp(1.0, -24));

	BeyondLimitChecks<float>("float");
	BeyondLimitChecks<IQ<24>>("IQ24");

	return FOCCheck::Finish();
}
