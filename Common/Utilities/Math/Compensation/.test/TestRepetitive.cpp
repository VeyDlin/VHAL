#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>


// Host tests of the plug-in repetitive controller. The structure is the plug-in repetitive control of Wang, Wang and Wang (ACC 2005,
// WeC02.7, Fig. 1, with Phi = 1 and K_g = 1 as the simplified case, and the learning gain K_g of the figure), which cites Hara,
// Yamamoto, Omata and Nakano (IEEE TAC 33(7), 1988, Theorem 1, as restated in Eq. (1)). The learning law of the block is the discrete
// form of Fig. 1 with the box filter as Q:
//
//   u(k) = (1 / M) sum_{i = 0..M-1} [ u(k - N - i) + L e(k - N - i) ],
//
// where N is the period in samples, M the number of taps of the causal moving average Q, L the learning gain and e the error. The
// reference of each test is that recursion in double, with zero history before the first tick.
//
// Bound, derived before the run. The block stores v(k) = u(k) + L e(k) and sums M of them, so each output carries the float rounding of
// one sum and one product per tick. The rounding of a period's additions is about 3 u |u|, with u = 2^-24, and it is carried into every
// later period once, because the recursion adds the stored value without gain. Over P periods the accumulated rounding is P times that.
// Test one has P = 10 periods, |u| up to 12 and M = 1: 10 * 3 * 6e-8 * 12 = 2.2e-5. Test two has P = 12, |u| up to 4 and M = 3: about
// 12 * 3 * 6e-8 * 4 = 9e-6. The checks allow 1e-4, which is more than four times the larger figure.
namespace {


constexpr double bound = 1.0e-4;


// The reference of the recursion in double, for a period n, taps m, gain l, and an error sequence e of length count.
void Reference(std::size_t period, std::size_t taps, double gain, const double* error, std::size_t count, double* output) {
	for (std::size_t k = 0; k < count; ++k) {
		double sum = 0.0;

		for (std::size_t i = 0; i < taps; ++i) {
			const std::size_t past = k >= period + i ? k - period - i : count;

			if (past < count) {
				sum += output[past] + gain * error[past];
			}
		}

		output[k] = sum / static_cast<double>(taps);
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

	// Three taps, period five, learning gain 0.8, twelve periods of a sinusoid plus a stepped offset. The taps average the stored values
	// of the last three periods' positions, which the reference does by the same index.
	{
		using Repetitive = Compensation::Repetitive<+[] {
			return Compensation::RepetitiveBuilder<float>().Period(5).QFilter(3).Learning(0.8f);
		}>;

		constexpr std::size_t count = 60;
		double error[count];
		double expected[count];

		for (std::size_t k = 0; k < count; ++k) {
			const double phase = 2.0 * 3.14159265358979323846 * static_cast<double>(k) / 5.0;

			error[k] = 0.3 * std::sin(phase) + 0.1 * static_cast<double>(k % 3);
		}

		Reference(5, 3, 0.8, error, count, expected);

		Repetitive repetitive;

		for (std::size_t k = 0; k < count; ++k) {
			const float correction = repetitive.Process(static_cast<float>(error[k]));

			VHAL_CHECK(Near(static_cast<double>(correction), expected[k], bound));
		}
	}

	// A zero error gives a zero output from rest, and a reset returns the controller to rest: after a reset the same error sequence gives
	// the same outputs as from a fresh object.
	{
		using Repetitive = Compensation::Repetitive<+[] {
			return Compensation::RepetitiveBuilder<float>().Period(4).QFilter(2).Learning(0.5f);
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
