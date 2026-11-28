#pragma once
#include <VHAL.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <array>
#include <cstddef>


// The median of the last Count samples, for an odd Count. The window keeps the samples in arrival order (the oldest is replaced) and in
// sorted order. A new sample removes the oldest from the sorted window by a linear search and a shift, and is inserted from the top by
// a shift, so each sample costs O(Count). The output is the middle of the sorted window. The window starts at zero, as the one-pole and
// the moving average do, so the first Count - 1 outputs are biased toward zero; Reset fills the window with a value.
template<RealType T, std::size_t Count>
class MedianFilter {
	static_assert(Count % 2 == 1, "the median needs an odd count");
	static_assert(Count >= 1, "the median needs at least one sample");

private:
	std::array<T, Count> ring{};
	std::array<T, Count> sorted{};
	std::size_t head = 0;

public:
	T Process(T input) {
		T oldest = ring[head];

		std::size_t index = 0;
		while (!(sorted[index] == oldest)) {
			++index;
		}
		for (; index + 1 < Count; ++index) {
			sorted[index] = sorted[index + 1];
		}

		std::size_t position = Count - 1;
		while (position > 0 && input < sorted[position - 1]) {
			sorted[position] = sorted[position - 1];
			--position;
		}
		sorted[position] = input;

		ring[head] = input;
		head = (head + 1) % Count;
		return sorted[Count / 2];
	}


	void Reset(T value) {
		ring.fill(value);
		sorted.fill(value);
		head = 0;
	}
};
