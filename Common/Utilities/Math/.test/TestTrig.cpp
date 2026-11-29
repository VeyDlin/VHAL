#include <Utilities/Math/Trig.h>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>


// Host tests of the float forms of Trig.h and of the double dispatch. The reference is the C library in double at the float argument
// (the exact value of the input), so each error includes the rounding of the result to float and the error of the float form.
//
// Bounds, absolute, in radians. They are derived in the header of Trig.h and are not widened to pass:
//   Sin, Cos: 9.5e-8 on [-1e4, 1e4], on [-8, 8] and on the domain edge [1e4, 2.5e4]: the derivation gives 9.2e-8 (the cosine
//     polynomial, taken by the odd quadrants of Sin and the even ones of Cos), rounded up.
//   Sin, Cos at the multiples of pi/2 in [-1e4, 1e4]: 3.1e-8, the derivation of the multiples in the header (the final rounding,
//     2.98e-8, and the split of pi/2 for |k| <= 6400).
//   Atan2: 5e-7. The derivation in the header gives 4.4e-7 for the worst path.
//   Asin, Acos: 6e-7. The derivation in the header gives 5.75e-7.
// Sampling: Sin and Cos (every float argument of the steps in main over [-1e4, 1e4] with step 1e-3 in double, the multiples
// of pi/2 with k in [-6400, 6400], a fine sweep on [-8, 8], the domain edge). Atan2 on a grid of magnitudes from 1e-30 to 1e30 in steps
// of a twentieth of a decade, in all four sign combinations, and on the unit circle with radii 1e-30, 1 and 1e30 (every 2e-5 radian).
// Asin and Acos on [-1, 1] with step 1e-5, on every float in [1 - 2^-10, 1] and its negative, and on every 1021st bit pattern of
// [0, 1] with both signs.


namespace {


int failureCount = 0;

constexpr double pi = 3.14159265358979323846;
constexpr double boundSinCos = 9.5e-8;
constexpr double boundMultiples = 3.1e-8;
constexpr double boundAtan2 = 5.0e-7;
constexpr double boundAsinAcos = 6.0e-7;


void Fail(int line, const char* what, double value, double bound) {
	failureCount++;
	std::fprintf(stderr, "TestTrig.cpp:%d: %s %.3e, bound %.2e\n", line, what, value, bound);
}


// The worst error of a sweep and the input where it occurs. A NaN result counts as an infinite error.
struct Worst {
	double error = 0.0;
	float at = 0.0f;
};


void Track(Worst& worst, float input, double error) {
	double measured = std::isnan(error) ? std::numeric_limits<double>::infinity() : error;
	if (measured > worst.error) {
		worst.error = measured;
		worst.at = input;
	}
}


void Report(int line, const char* label, const Worst& worst, double bound) {
	std::printf("  %-46s %.3e at %.9g, bound %.2e\n", label, worst.error, static_cast<double>(worst.at), bound);
	if (!(worst.error <= bound)) {
		Fail(line, label, worst.error, bound);
	}
}


// The sine and cosine sweeps of the float forms over an argument range, in double.
void SweepSinCos(double lo, double hi, double step, Worst& worstSin, Worst& worstCos) {
	for (double value = lo; value <= hi; value += step) {
		float x = static_cast<float>(value);
		double reference = static_cast<double>(x);
		Track(worstSin, x, std::fabs(static_cast<double>(Sin<float>(x)) - std::sin(reference)));
		Track(worstCos, x, std::fabs(static_cast<double>(Cos<float>(x)) - std::cos(reference)));
	}
}


// Arguments beyond the domain are not accurate, but the result must still be finite and in [-1, 1]. NaN and infinity have no
// angle, so both functions give NaN for them.
void CheckSinCosOutsideDomain(int line) {
	const float finiteArguments[] = {
		3.0e9f,
		-3.0e9f,
		1.0e7f,
		-1.0e7f,
		1.6e6f,
		-1.6e6f,
		1.0e30f,
		-1.0e30f,
		std::numeric_limits<float>::max(),
		-std::numeric_limits<float>::max()
	};
	for (float x : finiteArguments) {
		float s = Sin<float>(x);
		float c = Cos<float>(x);
		if (!std::isfinite(s) || std::fabs(s) > 1.0f) {
			Fail(line, "Sin outside the domain not in [-1, 1]", static_cast<double>(s), 1.0);
		}
		if (!std::isfinite(c) || std::fabs(c) > 1.0f) {
			Fail(line, "Cos outside the domain not in [-1, 1]", static_cast<double>(c), 1.0);
		}
	}

	const float infinity = std::numeric_limits<float>::infinity();
	const float notANumber = std::numeric_limits<float>::quiet_NaN();
	const float nonFinite[] = {infinity, -infinity, notANumber};
	for (float x : nonFinite) {
		if (!std::isnan(Sin<float>(x))) {
			Fail(line, "Sin of a non-finite argument is not NaN", static_cast<double>(Sin<float>(x)), 0.0);
		}
		if (!std::isnan(Cos<float>(x))) {
			Fail(line, "Cos of a non-finite argument is not NaN", static_cast<double>(Cos<float>(x)), 0.0);
		}
	}
}


// One case of a special value: the arguments, the exact value in double, and whether the result must have the sign of that value.
struct Special {
	float first;
	float second;
	double expected;
};


// Checks a finite special value against its exact value within the bound, and its sign, zeros included.
void CheckSpecial(int line, const char* label, float result, double expected, double bound) {
	bool signOk = std::signbit(result) == std::signbit(static_cast<float>(expected));
	double error = std::fabs(static_cast<double>(result) - expected);
	if (!(error <= bound) || !signOk) {
		Fail(line, label, error, bound);
	}
}


void CheckAtan2Specials(int line) {
	const float infinity = std::numeric_limits<float>::infinity();
	const Special cases[] = {
		{0.0f, 1.0f, 0.0},
		{-0.0f, 1.0f, -0.0},
		{0.0f, -1.0f, pi},
		{-0.0f, -1.0f, -pi},
		{0.0f, 0.0f, 0.0},
		{-0.0f, 0.0f, -0.0},
		{0.0f, -0.0f, pi},
		{-0.0f, -0.0f, -pi},
		{1.0f, 0.0f, pi / 2.0},
		{-1.0f, 0.0f, -pi / 2.0},
		{1.0f, -0.0f, pi / 2.0},
		{-1.0f, -0.0f, -pi / 2.0},
		{infinity, infinity, pi / 4.0},
		{infinity, -infinity, 3.0 * pi / 4.0},
		{-infinity, infinity, -pi / 4.0},
		{-infinity, -infinity, -3.0 * pi / 4.0},
		{infinity, 5.0f, pi / 2.0},
		{-infinity, -5.0f, -pi / 2.0},
		{5.0f, infinity, 0.0},
		{-5.0f, infinity, -0.0},
		{5.0f, -infinity, pi},
		{-5.0f, -infinity, -pi}
	};
	for (const Special& item : cases) {
		CheckSpecial(line, "Atan2 special value (Annex F)", Atan2<float>(item.first, item.second), item.expected, boundAtan2);
	}

	const float notANumber = std::numeric_limits<float>::quiet_NaN();
	if (!std::isnan(Atan2<float>(notANumber, 1.0f)) || !std::isnan(Atan2<float>(1.0f, notANumber))) {
		Fail(line, "Atan2 with a NaN argument is not NaN", 0.0, 0.0);
	}
}


void CheckAsinAcosSpecials(int line) {
	const float infinity = std::numeric_limits<float>::infinity();
	const float notANumber = std::numeric_limits<float>::quiet_NaN();

	CheckSpecial(line, "Asin(+0) is +0", Asin<float>(0.0f), 0.0, boundAsinAcos);
	CheckSpecial(line, "Asin(-0) is -0", Asin<float>(-0.0f), -0.0, boundAsinAcos);
	CheckSpecial(line, "Asin(1) is pi/2", Asin<float>(1.0f), pi / 2.0, boundAsinAcos);
	CheckSpecial(line, "Asin(-1) is -pi/2", Asin<float>(-1.0f), -pi / 2.0, boundAsinAcos);

	CheckSpecial(line, "Acos(+0) is pi/2", Acos<float>(0.0f), pi / 2.0, boundAsinAcos);
	CheckSpecial(line, "Acos(-0) is pi/2", Acos<float>(-0.0f), pi / 2.0, boundAsinAcos);
	CheckSpecial(line, "Acos(1) is +0", Acos<float>(1.0f), 0.0, boundAsinAcos);
	CheckSpecial(line, "Acos(-1) is pi", Acos<float>(-1.0f), pi, boundAsinAcos);

	const float outside[] = {2.0f, -2.0f, infinity, -infinity, notANumber};
	for (float x : outside) {
		if (!std::isnan(Asin<float>(x))) {
			Fail(line, "Asin outside [-1, 1] is not NaN", static_cast<double>(Asin<float>(x)), 0.0);
		}
		if (!std::isnan(Acos<float>(x))) {
			Fail(line, "Acos outside [-1, 1] is not NaN", static_cast<double>(Acos<float>(x)), 0.0);
		}
	}
}


// Atan2 over the grid of magnitudes, in all sign combinations, and over the unit circle at three radii.
void SweepAtan2(Worst& worst) {
	const int decades = 1200;
	float magnitudes[decades + 1];
	for (int k = 0; k <= decades; k++) {
		magnitudes[k] = static_cast<float>(std::pow(10.0, -30.0 + 0.05 * static_cast<double>(k)));
	}
	for (int i = 0; i <= decades; i++) {
		for (int j = 0; j <= decades; j++) {
			for (int signs = 0; signs < 4; signs++) {
				float y = (signs & 1) != 0 ? -magnitudes[i] : magnitudes[i];
				float x = (signs & 2) != 0 ? -magnitudes[j] : magnitudes[j];
				double reference = std::atan2(static_cast<double>(y), static_cast<double>(x));
				Track(worst, y, std::fabs(static_cast<double>(Atan2<float>(y, x)) - reference));
			}
		}
	}

	const double radii[] = {1.0e-30, 1.0, 1.0e30};
	for (double radius : radii) {
		for (double angle = -pi; angle <= pi; angle += 2.0e-5) {
			float y = static_cast<float>(radius * std::sin(angle));
			float x = static_cast<float>(radius * std::cos(angle));
			double reference = std::atan2(static_cast<double>(y), static_cast<double>(x));
			Track(worst, y, std::fabs(static_cast<double>(Atan2<float>(y, x)) - reference));
		}
	}
}


// The error of Asin or Acos (the function is chosen by the flag) at one float input against the double function.
double AsinAcosError(float x, bool isAsin) {
	double reference = isAsin ? std::asin(static_cast<double>(x)) : std::acos(static_cast<double>(x));
	double value = isAsin ? static_cast<double>(Asin<float>(x)) : static_cast<double>(Acos<float>(x));
	return std::fabs(value - reference);
}


void SweepAsinAcos(bool isAsin, Worst& worst) {
	for (int k = 0; k <= 200000; k++) {
		float x = static_cast<float>(-1.0 + 1.0e-5 * static_cast<double>(k));
		Track(worst, x, AsinAcosError(x, isAsin));
	}

	// Every float in [1 - 2^-10, 1] and its negative: the bit patterns between them.
	const std::uint32_t lowBits = std::bit_cast<std::uint32_t>(1.0f - 0.0009765625f);
	const std::uint32_t oneBits = std::bit_cast<std::uint32_t>(1.0f);
	for (std::uint32_t bits = lowBits; bits <= oneBits; bits++) {
		float x = std::bit_cast<float>(bits);
		Track(worst, x, AsinAcosError(x, isAsin));
		Track(worst, -x, AsinAcosError(-x, isAsin));
	}

	// Every 1021st bit pattern of [0, 1], with both signs.
	for (std::uint32_t bits = 0; bits <= oneBits; bits += 1021) {
		float x = std::bit_cast<float>(bits);
		Track(worst, x, AsinAcosError(x, isAsin));
		Track(worst, -x, AsinAcosError(-x, isAsin));
	}
}


// The calls of the wiki page, one for each public function, with the types they take in the page.
void CheckUsage(int line) {
	float heading = Atan2(1.0f, 1.0f) * (180.0f / 3.14159265f);
	float sine = Sin(0.5f);
	float cosine = Cos(0.5f);
	float arcsine = Asin(0.5f);
	float arccosine = Acos(0.5f);
	double doubleAngle = Atan2(1.0, 1.0);
	if (std::fabs(static_cast<double>(heading) - 45.0) > 1.0e-4 || std::fabs(static_cast<double>(sine) - std::sin(0.5)) > 1.0e-7
		|| std::fabs(static_cast<double>(cosine) - std::cos(0.5)) > 1.0e-7 || std::fabs(static_cast<double>(arcsine) - std::asin(0.5)) > 1.0e-6
		|| std::fabs(static_cast<double>(arccosine) - std::acos(0.5)) > 1.0e-6 || doubleAngle != std::atan2(1.0, 1.0)) {
		Fail(line, "the wiki usage gives a wrong value", static_cast<double>(heading), 45.0);
	}
}


// The double instances take the C library, so they agree with it exactly.
void CheckDoubleDispatch(int line) {
	const double samples[] = {0.3, -0.7, 2.5, 1.0e-9, 0.0};
	for (double x : samples) {
		if (Sin<double>(x) != std::sin(x) || Cos<double>(x) != std::cos(x)) {
			Fail(line, "double Sin or Cos is not the library", x, 0.0);
		}
	}
	const double pairs[][2] = {{0.4, 0.9}, {-3.0, -0.2}, {1.0e-30, 1.0e30}};
	for (const double (&pair)[2] : pairs) {
		if (Atan2<double>(pair[0], pair[1]) != std::atan2(pair[0], pair[1])) {
			Fail(line, "double Atan2 is not the library", pair[0], 0.0);
		}
	}
	const double unit[] = {0.5, -0.25, 1.0, -1.0};
	for (double x : unit) {
		if (Asin<double>(x) != std::asin(x)) {
			Fail(line, "double Asin is not the library", x, 0.0);
		}
		if (Acos<double>(x) != std::acos(x)) {
			Fail(line, "double Acos is not the library", x, 0.0);
		}
	}
	if (!std::isnan(Asin<double>(2.0)) || !std::isnan(Acos<double>(-2.0))) {
		Fail(line, "double Asin or Acos outside [-1, 1] is not NaN", 0.0, 0.0);
	}
}


}


int main() {
	std::printf("float Sin and Cos against double, absolute error\n");

	Worst worstSin;
	Worst worstCos;
	SweepSinCos(-1.0e4, 1.0e4, 1.0e-3, worstSin, worstCos);
	Report(__LINE__, "Sin: [-1e4, 1e4] step 1e-3", worstSin, boundSinCos);
	Report(__LINE__, "Cos: [-1e4, 1e4] step 1e-3", worstCos, boundSinCos);

	worstSin = Worst{};
	worstCos = Worst{};
	SweepSinCos(1.0e4, 2.5e4, 1.0e-2, worstSin, worstCos);
	Report(__LINE__, "Sin: [1e4, 2.5e4] step 1e-2 (domain edge)", worstSin, boundSinCos);
	Report(__LINE__, "Cos: [1e4, 2.5e4] step 1e-2 (domain edge)", worstCos, boundSinCos);

	worstSin = Worst{};
	worstCos = Worst{};
	SweepSinCos(-8.0, 8.0, 1.0e-6, worstSin, worstCos);
	Report(__LINE__, "Sin: [-8, 8] step 1e-6", worstSin, boundSinCos);
	Report(__LINE__, "Cos: [-8, 8] step 1e-6", worstCos, boundSinCos);

	worstSin = Worst{};
	worstCos = Worst{};
	for (std::int64_t k = -6400; k <= 6400; k++) {
		float x = static_cast<float>(static_cast<double>(k) * pi / 2.0);
		double reference = static_cast<double>(x);
		Track(worstSin, x, std::fabs(static_cast<double>(Sin<float>(x)) - std::sin(reference)));
		Track(worstCos, x, std::fabs(static_cast<double>(Cos<float>(x)) - std::cos(reference)));
	}
	Report(__LINE__, "Sin: multiples of pi/2 in [-1e4, 1e4]", worstSin, boundMultiples);
	Report(__LINE__, "Cos: multiples of pi/2 in [-1e4, 1e4]", worstCos, boundMultiples);

	// Exact values that do not depend on rounding: sin(0) = 0, cos(0) = 1, sin(pi/2) = 1, cos(pi) = -1
	if (Sin<float>(0.0f) != 0.0f || Cos<float>(0.0f) != 1.0f) {
		Fail(__LINE__, "sin(0) or cos(0)", 1.0, 0.0);
	}
	CheckSpecial(__LINE__, "Sin(+0) is +0", Sin<float>(0.0f), 0.0, boundSinCos);
	CheckSpecial(__LINE__, "Sin(-0) is -0", Sin<float>(-0.0f), -0.0, boundSinCos);
	CheckSpecial(__LINE__, "Cos(-0) is 1", Cos<float>(-0.0f), 1.0, boundSinCos);
	if (std::fabs(static_cast<double>(Sin<float>(static_cast<float>(pi / 2.0))) - 1.0) > 1.0e-7) {
		Fail(__LINE__, "sin(pi/2)", 1.0, 1.0e-7);
	}
	if (std::fabs(static_cast<double>(Cos<float>(static_cast<float>(pi))) + 1.0) > 1.0e-7) {
		Fail(__LINE__, "cos(pi)", 1.0, 1.0e-7);
	}

	std::printf("Sin and Cos outside the domain: range and non-finite input\n");
	CheckSinCosOutsideDomain(__LINE__);

	std::printf("float Atan2 against double, absolute error\n");
	Worst worstAtan2;
	SweepAtan2(worstAtan2);
	Report(__LINE__, "Atan2: magnitudes 1e-30..1e30, all signs, and the circle", worstAtan2, boundAtan2);

	std::printf("float Asin and Acos against double, absolute error\n");
	Worst worstAsin;
	SweepAsinAcos(true, worstAsin);
	Report(__LINE__, "Asin: [-1, 1], the ends, and every 1021st pattern", worstAsin, boundAsinAcos);
	Worst worstAcos;
	SweepAsinAcos(false, worstAcos);
	Report(__LINE__, "Acos: [-1, 1], the ends, and every 1021st pattern", worstAcos, boundAsinAcos);

	std::printf("Annex F special values, signs of zero, NaN and the domain\n");
	CheckAtan2Specials(__LINE__);
	CheckAsinAcosSpecials(__LINE__);

	std::printf("double instances against the C library, and the wiki usage\n");
	CheckDoubleDispatch(__LINE__);
	CheckUsage(__LINE__);

	if (failureCount != 0) {
		std::fprintf(stderr, "TestTrig: %d failure(s)\n", failureCount);
		return 1;
	}
	std::printf("TestTrig: all checks passed\n");
	return 0;
}
