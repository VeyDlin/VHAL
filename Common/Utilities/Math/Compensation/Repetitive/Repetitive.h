#pragma once
#include <Utilities/Math/Compensation/Repetitive/Builder.h>
#include <Utilities/Math/Filter/MovingAverage.h>
#include <Utilities/Math/Signal/DelayLine.h>
#include <concepts>
#include <cstddef>


namespace Compensation {


// The plug-in repetitive compensation of a periodic error. With the period N in samples, M taps of the centred zero-phase filter Q, and
// the learning gain L, the correction of the tick k is
//
//   u(k) = (1 / M) sum_{j = -h..h} v(k - N + j),        v(k) = u(k) + L e(k),        h = (M - 1) / 2,
//
// which is u(k) = Q [u(k - N) + L e(k - N)] of Wang, Wang and Wang (ACC 2005, Fig. 1, with Phi = 1 and K_g = L), with Q the zero-phase
// form of their Eq. (2) (z + 2 + z^-1) / 4 in the box weights 1 / M, which the block chooses. The window reaches h samples on both sides
// of the delayed sample, so the filter adds no phase: the Q of the block has a real transfer function, and the learned signal is not
// lagged. The window is causal in the loop because the period is longer than the window: M < N. The block keeps v in a delay line of
// N - h values (Signal::DelayLine), read at the depth N - h: each tick's read is v(k - N + h), the newest sample of the window, and the box
// average over the last M reads (Filter::MovingAverage) is the mean of v(k - N - h) to v(k - N + h). The caller adds the correction to
// its PID output:
//
//   float correction = repetitive.Process(referenceMinusFeedback);
//
// With one tap the memory is exactly one period, and the correction of the tick k is the learned value of the same phase one period
// earlier. The stability of the loop depends on the plant (Hara et al. 1988, Theorem 1, Eq. (1) of the ACC paper), and the block checks
// only the learning gain, which must lie in (0, 1]: the memory does not grow without an error, and the gain does not overshoot the error
// it corrects.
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
	static_assert(!hasTaps || config.TapsValue() % 2 == 1, "Repetitive: QFilter taps must be odd");
	static_assert(
		!hasPeriod || !hasTaps || config.TapsValue() < config.PeriodValue(),
		"Repetitive: QFilter taps must be below the period"
	);
	static_assert(
		!hasLearning || (Real(0) < config.LearningValue() && config.LearningValue() <= Real(1)),
		"Repetitive: Learning gain must be above zero and at most one"
	);

	static constexpr std::size_t period = config.PeriodValue();
	static constexpr std::size_t taps = config.TapsValue();
	static constexpr std::size_t half = taps > 0 ? (taps - 1) / 2 : 0;
	// The read depth is period - half, and the line holds that many values: a read at the depth of the capacity is the oldest value.
	static constexpr std::size_t readDepth = period > half ? period - half : 0;
	static constexpr Real learning = config.LearningValue();

	Signal::DelayLine<Real, readDepth> line;
	MovingAverage<Real, taps> average;


public:
	constexpr Repetitive() = default;


	// The correction of this tick, the box average of the stored values one period earlier, and the stored value of this tick for the next
	// period. The average's last M inputs are the reads of the last M ticks at the depth period - half, which are the stored values from
	// period - half - (M - 1) = period - half - 2h to period - half, that is the taps from period - half to period + half of the window.
	Real Process(Real error) {
		const Real correction = average.Process(line.Delayed(readDepth));

		line.Push(correction + learning * error);

		return correction;
	}


	// Clears the memory: the next period starts from zero, as a fresh object does.
	void Reset() {
		line = Signal::DelayLine<Real, readDepth>{};
		average.Reset();
	}
};


}
