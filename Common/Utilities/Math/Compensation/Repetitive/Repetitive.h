#pragma once
#include <Utilities/Math/Compensation/Repetitive/Builder.h>
#include <array>
#include <concepts>
#include <cstddef>


namespace Compensation {


// The plug-in repetitive compensation of a periodic error. With the period N in samples, M taps of the causal moving average Q, and the
// learning gain L, the correction of the tick k is
//
//   u(k) = (1 / M) sum_{i = 0..M-1} v(k - N - i),        v(k) = u(k) + L e(k),
//
// which is u(k) = Q [u(k - N) + L e(k - N)] of Wang, Wang and Wang (ACC 2005, Fig. 1, with Phi = 1 and K_g = L), with Q the moving
// average. The block keeps v in one ring of N + M - 1 values. The caller adds the correction to its PID output:
//
//   float correction = repetitive.Process(referenceMinusFeedback);
//
// With one tap the memory is exactly one period, and the correction of the tick k is the learned value of the same phase one period
// earlier. A causal Q of more taps lags the learned signal by (M - 1) / 2 samples; the block has no phase lead, so the lag is the
// caller's to account for. The stability of the loop depends on the plant (Hara et al. 1988, Theorem 1, Eq. (1) of the ACC paper), and
// the block checks only the learning gain, which must lie in (0, 1]: the memory does not grow without an error, and the gain does not
// overshoot the error it corrects.
template<auto Make>
requires RepetitiveBuilderType<decltype(Make())>
class Repetitive {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasPeriod = config.HasPeriod();
	static constexpr bool hasTaps = config.HasTaps();
	static constexpr bool hasLearning = config.HasLearning();

	static_assert(hasPeriod, "Repetitive: give Period");
	static_assert(hasTaps, "Repetitive: give QFilter");
	static_assert(hasLearning, "Repetitive: give Learning");
	static_assert(!hasPeriod || config.PeriodValue() > 0, "Repetitive: Period must be positive");
	static_assert(!hasTaps || config.TapsValue() > 0, "Repetitive: QFilter taps must be positive");
	static_assert(
		!hasLearning || (Real(0) < config.LearningValue() && config.LearningValue() <= Real(1)),
		"Repetitive: Learning gain must be above zero and at most one"
	);

	static constexpr std::size_t period = config.PeriodValue();
	static constexpr std::size_t taps = config.TapsValue();
	static constexpr std::size_t capacity = period + taps - 1;
	static constexpr Real learning = config.LearningValue();

	std::array<Real, capacity> history{};
	std::size_t head = 0;


public:
	constexpr Repetitive() = default;


	// The correction of this tick, from the values one period earlier, and the stored value of this tick for the next period.
	Real Process(Real error) {
		Real sum = Real(0);

		for (std::size_t i = 0; i < taps; ++i) {
			sum += history[(head + capacity - period - i) % capacity];
		}

		const Real correction = sum / static_cast<Real>(taps);

		history[head] = correction + learning * error;
		head = (head + 1) % capacity;

		return correction;
	}


	// Clears the memory: the next period starts from zero, as a fresh object does.
	void Reset() {
		history.fill(Real(0));
		head = 0;
	}
};


}
