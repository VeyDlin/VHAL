#pragma once
#include "IQ.h"


namespace IQDetail {


// The square root of an integer, rounded to the nearest integer, by the digit-by-digit method: the root is built two bits at a
// time from the top bit, and each step compares and subtracts, so no division is needed. Any uint64 radicand is accepted: the root is below 2^32, and the
// first bit pair, at 2^62, covers bits 62 and 63. The floor
// r of the root is the largest r with r * r <= radicand, and the remainder radicand - r * r is at most 2 r. The root of an integer
// is never a half integer, so there is no tie. The midpoint (r + 1/2)^2 is r * r + r + 1/4, so the radicand lies above it exactly
// when the remainder is at least r + 1, that is greater than r; then the root rounds up.
constexpr uint64 RoundedSquareRoot(uint64 radicand) {
	uint64 remainder = radicand;
	uint64 root = 0;
	uint64 bit = uint64(1) << 62;
	while (bit > remainder) {
		bit >>= 2;
	}
	while (bit != 0) {
		if (remainder >= root + bit) {
			remainder -= root + bit;
			root = (root >> 1) + bit;
		} else {
			root >>= 1;
		}
		bit >>= 2;
	}
	if (remainder > root) {
		root++;
	}
	return root;
}


}


// Square root of an IQ value. The root of raw x is the integer nearest sqrt(x_raw * 2^Q), so the result is the nearest raw value
// to the exact root: its error is at most half a raw value, 2^-(Q+1). A negative value and zero give zero.
template<int Q, int L>
constexpr IQ<Q, L> sqrt(IQ<Q, L> x) {
	if (x.raw <= 0) {
		return IQ<Q, L>::FromRaw(0);
	}

	// x_raw < 2^31 and Q <= 30, so the radicand is below 2^61 and the root is below 2^31.
	uint64 radicand = static_cast<uint64>(x.raw) << Q;
	return IQ<Q, L>::FromRaw(static_cast<int32>(IQDetail::RoundedSquareRoot(radicand)));
}
