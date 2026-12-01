#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>
#include <VhalCheck.h>
#include <cmath>
#include <complex>
#include <cstddef>


// Host tests of the plug-in repetitive controller. The structure is the plug-in repetitive control of Wang, Wang and Wang (ACC 2005,
// WeC02.7, Fig. 1, with Phi = 1 and K_g = L, the learning gain), which cites Hara, Yamamoto, Omata and Nakano (IEEE TAC 33(7), 1988,
// Theorem 1, as restated in their Eq. (1)). The filter Q is the zero-phase form of their Eq. (2), (z + 2 + z^-1) / 4, in its general
// centred form: M taps, M odd, the box weights 1 / M (the block's choice; Eq. (2) is the triangular case M = 3 with weights 1, 2, 1).
// The learning law of the block is
//
//   u(k) = (1 / M) sum_{j = -h..h} [ u(k - N + j) + L e(k - N + j) ],     h = (M - 1) / 2,
//
// where N is the period in samples, L the learning gain and e the error. The reference of each test is that recursion in double, with
// zero history before the first tick. The window reaches h samples on both sides of the delayed one, which is causal in the loop because M < N.
//
// Zero-phase form. With Q(w) = (1 / M) sum_{j = -h..h} cos(j w), the closed form is
//
//   Q(w) = sin(M w / 2) / (M sin(w / 2)),     w in (0, 2 pi),
//
// and Q is real, so the window adds no phase. Derivation: the sum of the M unit phasors e^{-jwj} is the Dirichlet kernel, with the closed
// form above. |Q(w)| <= 1, since |sum of M unit phasors| <= M. At w = 0, Q = 1.
//
// Residual at the harmonic m. The plant is a unit delay, y(k) = c(k - 1) + d(k), with the controller's correction c, the disturbance d,
// and the error e = -y. For d(k) = sin(w k) with w = 2 pi m / N (so e^{-jwN} = 1), the phasor of c is C, and with the window Q
//
//   C = Q [ C (1 - L e^{-jw}) - L D ],       Y = e^{-jw} C + D,
//
// so the steady residual is Y = H D with H(w) = (1 - Q) / (1 - Q + Q L e^{-jw}), and the amplitude is |H|. The check compares the
// residual of the last period with Im(H e^{jwk}). With M = 1, Q = 1 and H = 0: the residual is cancelled.
//
// Norm condition (NTNU Eq. (1), Phi = 1, K = L). On the test plant P(z) = z^-1: the roots of 1 + L z^-1 lie at -L, inside the unit
// circle for L < 1, and sup_w |Q(w)| / |1 + L e^{-jw}| < 1 is checked on a grid. For M = 3 the bound 1 - L > |Q(pi)| = 1/3 gives
// L < 2/3, so the test uses L = 1/2.
//
// Bound, derived before the run. The block stores v(k) = u(k) + L e(k) and its box average (Filter::MovingAverage) carries the float
// rounding of the window's sum update and of its division per tick: three operations, each at most u times the sum's magnitude M |u|
// over M, so about 3 u |u| per tick. The rounding of a period's additions is about 3 u |u|, with u = 2^-24, and it is carried into every
// later period once, because the recursion adds the stored value without gain. Over P periods the accumulated rounding is P times that.
// Test one has P = 10 periods, |u| up to 12 and M = 1: 10 * 3 * 6e-8 * 12 = 2.2e-5. Test two has P = 12, |u| up to 4 and M = 3: about
// 12 * 3 * 6e-8 * 4 = 9e-6. Test three has P = 40 periods and |y| <= 1.5 (|H| <= 1 times the disturbance and the correction): about
// 40 * 3 * 6e-8 * 1.5 = 2e-5. The checks allow 1e-4, which is more than four times the largest figure. The transient of the closed
// loop from rest is taken as settled after 39 periods: the homogeneous part is a sum of modes of the loop, which the norm condition
// keeps inside the unit circle (Hara et al. 1988, as restated), and the last-period check reports a transient that is not settled.
namespace {


constexpr double bound = 1.0e-4;
constexpr double pi = 3.14159265358979323846;


// The zero-phase box Q(w) of M taps in double, by the direct sum of the cosines.
double BoxDirect(std::size_t taps, double omega) {
	const long half = static_cast<long>(taps - 1) / 2;
	double sum = 0.0;

	for (long j = -half; j <= half; ++j) {
		sum += std::cos(static_cast<double>(j) * omega);
	}

	return sum / static_cast<double>(taps);
}


// The closed form of the same box, for w in (0, 2 pi).
double BoxClosed(std::size_t taps, double omega) {
	const double m = static_cast<double>(taps);

	return std::sin(m * omega / 2.0) / (m * std::sin(omega / 2.0));
}


// The steady residual of the closed loop at the tick k, for the harmonic 1 of the period: Im(H e^{jwk}), with H from the derivation.
double Prediction(std::size_t period, std::size_t taps, double gain, std::size_t k) {
	const double omega = 2.0 * pi / static_cast<double>(period);
	const double q = BoxDirect(taps, omega);
	const std::complex<double> phase = std::exp(std::complex<double>(0.0, -omega));
	const std::complex<double> h = (1.0 - q) / (1.0 - q + q * gain * phase);
	const std::complex<double> rotation = std::exp(std::complex<double>(0.0, omega * static_cast<double>(k)));

	return (h * rotation).imag();
}


// The reference of the open-sequence recursion in double, for a period n, taps m (centred), gain l, and an error sequence e.
void Reference(std::size_t period, std::size_t taps, double gain, const double* error, std::size_t count, double* output) {
	const long half = static_cast<long>(taps - 1) / 2;

	for (std::size_t k = 0; k < count; ++k) {
		double sum = 0.0;

		for (std::size_t i = 0; i < taps; ++i) {
			const long past = static_cast<long>(k) - static_cast<long>(period) + static_cast<long>(i) - half;

			if (past >= 0) {
				sum += output[past] + gain * error[past];
			}
		}

		output[k] = sum / static_cast<double>(taps);
	}
}


// The closed loop in double: the disturbance d(k) = sin(2 pi k / N) acts on a unit-delay plant, y(k) = c(k - 1) + d(k), and the error is
// e(k) = -y(k). The window is centred, or causal (the mutant of the teeth check: the delayed window reaches back one period only).
template<std::size_t Count>
void LoopReference(std::size_t period, std::size_t taps, bool centred, double gain, double (&residual)[Count]) {
	const long half = static_cast<long>(taps - 1) / 2;
	const long n = static_cast<long>(period);
	double stored[Count] = {};
	double previous = 0.0;

	for (std::size_t k = 0; k < Count; ++k) {
		const long tick = static_cast<long>(k);

		residual[k] = previous + std::sin(2.0 * pi * static_cast<double>(k) / static_cast<double>(period));

		const double error = -residual[k];
		double sum = 0.0;

		for (std::size_t i = 0; i < taps; ++i) {
			const long past = centred ? tick - n + static_cast<long>(i) - half : tick - n - static_cast<long>(i);

			if (past >= 0) {
				sum += stored[past];
			}
		}

		const double correction = sum / static_cast<double>(taps);

		stored[k] = correction + gain * error;
		previous = correction;
	}
}


bool Near(double value, double expected, double tolerance) {
	return std::fabs(value - expected) <= tolerance;
}


}


int main() {
	// One tap, period four, learning gain one half, ten periods of a periodic error. The output is checked at every tick.
	{
		using Repetitive = Compensation::Repetitive<+[] {
			return Compensation::RepetitiveBuilder<float>().Period(4).QFilter(1).Learning(0.5f);
		}>;

		const double pattern[4] = {1.0, -2.0, 0.5, 0.25};
		constexpr std::size_t count = 40;
		double error[count];
		double expected[count];

		for (std::size_t k = 0; k < count; ++k) {
			error[k] = pattern[k % 4];
		}

		Reference(4, 1, 0.5, error, count, expected);

		Repetitive repetitive;

		for (std::size_t k = 0; k < count; ++k) {
			const float correction = repetitive.Process(static_cast<float>(error[k]));

			VHAL_CHECK(Near(static_cast<double>(correction), expected[k], bound));
		}
	}

	// Three taps, period five, learning gain one half, twelve periods of a sinusoid plus a stepped offset. The window is centred on the
	// delayed sample, so the reference uses the same index. The learning gain is one half: the norm condition of Test three needs L < 2/3.
	{
		using Repetitive = Compensation::Repetitive<+[] {
			return Compensation::RepetitiveBuilder<float>().Period(5).QFilter(3).Learning(0.5f);
		}>;

		constexpr std::size_t count = 60;
		double error[count];
		double expected[count];

		for (std::size_t k = 0; k < count; ++k) {
			const double phase = 2.0 * pi * static_cast<double>(k) / 5.0;

			error[k] = 0.3 * std::sin(phase) + 0.1 * static_cast<double>(k % 3);
		}

		Reference(5, 3, 0.5, error, count, expected);

		Repetitive repetitive;

		for (std::size_t k = 0; k < count; ++k) {
			const float correction = repetitive.Process(static_cast<float>(error[k]));

			VHAL_CHECK(Near(static_cast<double>(correction), expected[k], bound));
		}
	}

	// The closed loop, period five, three taps, learning gain one half, forty periods of the harmonic 1 of the disturbance.
	{
		constexpr std::size_t period = 5;
		constexpr std::size_t taps = 3;
		constexpr double gain = 0.5;
		constexpr std::size_t count = 200;

		using Repetitive = Compensation::Repetitive<+[] {
			return Compensation::RepetitiveBuilder<float>().Period(5).QFilter(3).Learning(0.5f);
		}>;

		// Q at the harmonics: |Q| <= 1, and the direct sum equals the closed form at each harmonic m >= 1.
		for (std::size_t m = 0; m < period; ++m) {
			const double omega = 2.0 * pi * static_cast<double>(m) / static_cast<double>(period);
			const double direct = BoxDirect(taps, omega);

			VHAL_CHECK(std::fabs(direct) <= 1.0);

			if (m > 0) {
				VHAL_CHECK(Near(direct, BoxClosed(taps, omega), 1.0e-12));
			}
		}

		// The norm condition of NTNU Eq. (1) on the test plant P = z^-1, K = L: sup |Q| / |1 + L e^{-jw}| < 1, on a grid of 1024 points.
		double supremum = 0.0;

		for (std::size_t i = 0; i <= 1024; ++i) {
			const double omega = pi * static_cast<double>(i) / 1024.0;
			const double q = BoxDirect(taps, omega);
			const double magnitude = std::fabs(q) / std::abs(1.0 + gain * std::exp(std::complex<double>(0.0, -omega)));

			if (magnitude > supremum) {
				supremum = magnitude;
			}
		}

		VHAL_CHECK(supremum < 1.0);

		// The block against the centred reference, sample by sample, and the residual of the last period against Im(H e^{jwk}).
		double reference[count];
		LoopReference(period, taps, true, gain, reference);

		Repetitive repetitive;
		float correction = 0.0f;
		double measured[count];

		for (std::size_t k = 0; k < count; ++k) {
			const float disturbance = static_cast<float>(std::sin(2.0 * pi * static_cast<double>(k) / static_cast<double>(period)));
			const float residual = correction + disturbance;

			measured[k] = static_cast<double>(residual);
			correction = repetitive.Process(-residual);

			VHAL_CHECK(Near(measured[k], reference[k], bound));
		}

		for (std::size_t k = count - period; k < count; ++k) {
			VHAL_CHECK(Near(measured[k], Prediction(period, taps, gain, k), bound));
		}

		// The teeth: a causal window, whose taps read v(k - N - i) for i = 0..M-1, fails the zero-phase check at the same tolerance.
		double causal[count];
		LoopReference(period, taps, false, gain, causal);

		double worst = 0.0;

		for (std::size_t k = count - period; k < count; ++k) {
			const double deviation = std::fabs(causal[k] - Prediction(period, taps, gain, k));

			if (deviation > worst) {
				worst = deviation;
			}
		}

		VHAL_CHECK(worst > bound);
	}

	// A zero error gives a zero output from rest, and a reset returns the controller to rest: after a reset the same error sequence gives
	// the same outputs as from a fresh object.
	{
		using Repetitive = Compensation::Repetitive<+[] {
			return Compensation::RepetitiveBuilder<float>().Period(4).QFilter(3).Learning(0.5f);
		}>;

		Repetitive repetitive;

		for (int k = 0; k < 8; ++k) {
			VHAL_CHECK(Near(static_cast<double>(repetitive.Process(0.0f)), 0.0, 0.0));
		}

		const float first = repetitive.Process(1.0f);
		repetitive.Reset();

		VHAL_CHECK(Near(static_cast<double>(repetitive.Process(1.0f)), static_cast<double>(first), 0.0));
	}

	return VhalCheck::Finish("TestRepetitive");
}
