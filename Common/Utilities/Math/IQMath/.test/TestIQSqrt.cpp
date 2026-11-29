#include <Utilities/Math/IQMath/IQMath.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstdint>


// Host tests of the IQ square root against a double reference over the whole positive raw range of IQ<16>, IQ<20>, IQ<24> and IQ<30>.
//
// The root of raw value x is the integer nearest to sqrt(x.raw * 2^Q), so the error in raw values is at most one half:
//   |root.raw - sqrt(x.raw * 2^Q)| <= 1/2 exactly.
// The reference is computed in double. The radicand x.raw * 2^Q is an integer below 2^61 with at most 31 significant bits, so it is
// exact in double; std::sqrt is correctly rounded, so its error is at most half an ulp of a value below 2^31, which is 2^-23. The
// bound therefore is 1/2 + 2^-20 raw values.
//
// The domain: every raw value from 1 to 2^20 (exhaustive), every power of two up to 2^30 with its two neighbours on each side, the
// top of the range, and a dense sweep of 7919 steps from 2^20 to INT32_MAX. A floor (one raw value of error) would fail the bound.
// Zero and negative values give zero.


namespace {


constexpr int64 exhaustiveLimit = int64(1) << 20;
constexpr int64 denseStep = 7919;


// The root of one raw value against the double root, in raw values. Returns the error.
template<int Q>
double RootErrorRaw(int32 raw) {
	IQ<Q> x = IQ<Q>::FromRaw(raw);
	IQ<Q> root = sqrt(x);
	double reference = std::sqrt(static_cast<double>(raw) * static_cast<double>(IQ<Q>::one));
	return std::fabs(static_cast<double>(root.raw) - reference);
}


template<int Q>
void CheckRootRange() {
	const double bound = 0.5 + 1.0 / 1048576.0;
	double maxError = 0.0;

	for (int64 raw = 1; raw <= exhaustiveLimit; ++raw) {
		double error = RootErrorRaw<Q>(static_cast<int32>(raw));
		if (error > maxError) {
			maxError = error;
		}
	}

	for (int k = 0; k <= 30; ++k) {
		int64 power = int64(1) << k;
		for (int64 offset = -2; offset <= 2; ++offset) {
			int64 raw = power + offset;
			if (raw < 1 || raw > INT32_MAX) {
				continue;
			}
			double error = RootErrorRaw<Q>(static_cast<int32>(raw));
			if (error > maxError) {
				maxError = error;
			}
		}
	}

	for (int64 raw = INT32_MAX - 2; raw <= INT32_MAX; ++raw) {
		double error = RootErrorRaw<Q>(static_cast<int32>(raw));
		if (error > maxError) {
			maxError = error;
		}
	}

	for (int64 raw = exhaustiveLimit; raw <= INT32_MAX; raw += denseStep) {
		double error = RootErrorRaw<Q>(static_cast<int32>(raw));
		if (error > maxError) {
			maxError = error;
		}
	}

	VHAL_CHECK(maxError <= bound);
}


void CheckZeroAndNegativeGiveZero() {
	VHAL_CHECK(sqrt(IQ<16>::FromRaw(0)).raw == 0);
	VHAL_CHECK(sqrt(IQ<30>::FromRaw(0)).raw == 0);
	VHAL_CHECK(sqrt(IQ<16>::FromRaw(-1)).raw == 0);
	VHAL_CHECK(sqrt(IQ<24>::FromRaw(INT32_MIN)).raw == 0);
}


// Squares of exact roots come out exact: the root of (k / 2^(Q/2))^2 for an even Q is k / 2^(Q/2).
void CheckExactSquares() {
	VHAL_CHECK(sqrt(IQ<16>::FromRaw(1 << 16)).raw == 1 << 16);
	VHAL_CHECK(sqrt(IQ<16>::FromRaw(1 << 17)).raw == 92682);
	VHAL_CHECK(sqrt(IQ<20>::FromRaw(1 << 20)).raw == 1 << 20);
	VHAL_CHECK(sqrt(IQ<30>::FromRaw(1 << 30)).raw == 1 << 30);
}


}


int main() {
	CheckRootRange<16>();
	CheckRootRange<20>();
	CheckRootRange<24>();
	CheckRootRange<30>();
	CheckZeroAndNegativeGiveZero();
	CheckExactSquares();
	return VhalCheck::Finish("TestIQSqrt");
}
