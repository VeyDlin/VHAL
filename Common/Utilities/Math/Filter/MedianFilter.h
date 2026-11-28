#pragma once
#include <VHAL.h>
#include <Utilities/Math/IQMath/IQ.h>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>


// The median of the last Count samples, for an odd Count. The window keeps each sample in its slot of a ring, in arrival order, and a
// list of the slots in ascending order of their values. A new sample removes the oldest slot from the list by a linear search and a
// shift, and is inserted from the top by a shift, so each sample costs O(Count). The output is the value of the middle slot of the list.
// A NaN sorts above every number, so the list stays in one order and a NaN is removed like any other sample. The window starts at zero,
// as the one-pole and the moving average do, so the first Count - 1 outputs are biased toward zero; Reset fills the window with a value.
namespace MedianDetail {


// The list of slots in the order of the first samples: slot i is at position i.
template<std::size_t Count>
constexpr std::array<std::size_t, Count> IdentityOrder() {
	std::array<std::size_t, Count> result{};
	for (std::size_t index = 0; index < Count; ++index) {
		result[index] = index;
	}
	return result;
}


}


template<RealType T, std::size_t Count>
class MedianFilter {
	static_assert(Count % 2 == 1, "the median needs an odd count");
	static_assert(Count >= 1, "the median needs at least one sample");

private:
	std::array<T, Count> ring{};
	std::array<std::size_t, Count> order = MedianDetail::IdentityOrder<Count>();
	std::size_t head = 0;

public:
	T Process(T input) {
		std::size_t index = 0;
		while (order[index] != head) {
			++index;
		}
		for (; index + 1 < Count; ++index) {
			order[index] = order[index + 1];
		}

		std::size_t position = Count - 1;
		// Without the pragma the compiler peels this loop for a small window, and each copy repeats the NaN checks of Before. The loop
		// condition is a single test: GCC 14 ignores the annotation of a condition joined with &&.
#pragma GCC unroll 1
		for (; position > 0; --position) {
			if (!Before(input, ring[order[position - 1]])) {
				break;
			}
			order[position] = order[position - 1];
		}
		order[position] = head;
		ring[head] = input;
		head = (head + 1) % Count;
		return ring[order[Count / 2]];
	}


	void Reset(T value) {
		ring.fill(value);
		order = MedianDetail::IdentityOrder<Count>();
		head = 0;
	}


private:
	// The order of the list: a < b, with a NaN above every number and equal to another NaN.
	static constexpr bool Before(T first, T second) {
		if constexpr (std::floating_point<T>) {
			if (std::isnan(second)) {
				return !std::isnan(first);
			}
			if (std::isnan(first)) {
				return false;
			}
		}
		return first < second;
	}
};
