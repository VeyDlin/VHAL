#pragma once
#include <VHAL.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <array>
#include <cstddef>
#include <type_traits>


// The mean of the last Count samples. The running sum is sum += x[n] - x[n - Count]. For an IQ type the sum is an int64 of raw values,
// which is exact, and the output is the raw mean rounded to the nearest raw value (ties away from zero) and saturated. For a
// floating-point type the sum is of that type and is recomputed from the window once per Count samples, so its rounding does not
// accumulate; between two recomputations it takes at most Count roundings. The window starts at zero.
template<RealType T, std::size_t Count>
class MovingAverage {
	static_assert(Count >= 1, "the moving average needs at least one sample");

private:
	using Sum = std::conditional_t<IQType<T>, int64, T>;

	std::array<T, Count> window{};
	Sum sum = Sum(0);
	std::size_t head = 0;

public:
	T Process(T input) {
		T oldest = window[head];
		window[head] = input;
		head = (head + 1) % Count;

		if constexpr (IQType<T>) {
			sum += static_cast<int64>(input.raw) - static_cast<int64>(oldest.raw);
			return T::FromRaw(IQDetail::DivideRaw(sum, static_cast<int64>(Count)));
		} else {
			// The running sum is recomputed from the window each time the ring wraps, so its rounding restarts every Count samples.
			if (head == 0) {
				sum = T(0);
				for (const T& value : window) {
					sum += value;
				}
			} else {
				sum += input - oldest;
			}
			return sum / static_cast<T>(Count);
		}
	}


	// Clears the window and the sum, so the next output is that of a new filter.
	void Reset() {
		window.fill(T(0));
		sum = Sum(0);
		head = 0;
	}
};
