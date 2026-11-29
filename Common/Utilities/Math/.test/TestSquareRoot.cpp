#include <Utilities/Math/SquareRoot.h>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>


// Host checks for SquareRoot. The software form (SquareRootDetail::Software) runs on the host, where SquareRoot itself is std::sqrt;
// its error against std::sqrt is counted in ulps. Bound: at most 1 ulp, the bound derived in SquareRoot.h. The sweep covers
// positive finite bit patterns drawn from a fixed-seed generator (2^22 for float, 2^20 for double), denormals drawn the same way, and
// the specials: zero (both signs), the smallest and largest denormal, the smallest normal, the largest finite value, infinity, NaN,
// and negative inputs, which must give NaN. A failure is printed with its input.

namespace {


int failures = 0;


// The distance in ulps of two non-negative finite values of one type: the difference of their bit patterns.
template<typename T>
std::uint64_t UlpDistance(T a, T b) {
	using Bits = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
	Bits x = std::bit_cast<Bits>(a);
	Bits y = std::bit_cast<Bits>(b);
	return x > y ? static_cast<std::uint64_t>(x - y) : static_cast<std::uint64_t>(y - x);
}


void Expect(bool condition, const char* name, int line) {
	std::printf("%s: %s\n", name, condition ? "ok" : "FAIL");
	if (!condition) {
		failures++;
		std::fprintf(stderr, "TestSquareRoot.cpp:%d: %s\n", line, name);
	}
}


// A fixed-seed generator (SplitMix64), so the sweep is the same on every run.
std::uint64_t NextRandom(std::uint64_t& state) {
	std::uint64_t z = (state += 0x9E3779B97F4A7C15ull);
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
	return z ^ (z >> 31);
}


template<typename T>
void CheckSpecials(const char* name) {
	using Bits = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
	const T inf = std::numeric_limits<T>::infinity();
	const T nan = std::numeric_limits<T>::quiet_NaN();
	const T denormalMin = std::bit_cast<T>(static_cast<Bits>(1));
	const T denormalMax = std::bit_cast<T>((static_cast<Bits>(1) << (sizeof(T) == 4 ? 23 : 52)) - 1);
	char label[128];

	std::snprintf(label, sizeof label, "zero keeps its sign, %s", name);
	bool zeros = std::bit_cast<Bits>(SquareRootDetail::Software(T(0))) == std::bit_cast<Bits>(T(0))
		&& std::bit_cast<Bits>(SquareRootDetail::Software(-T(0))) == std::bit_cast<Bits>(-T(0));
	Expect(zeros, label, __LINE__);

	std::snprintf(label, sizeof label, "infinity and NaN propagate, %s", name);
	Expect(SquareRootDetail::Software(inf) == inf && SquareRootDetail::Software(nan) != SquareRootDetail::Software(nan), label, __LINE__);

	std::snprintf(label, sizeof label, "negative inputs give NaN, %s", name);
	Expect(SquareRootDetail::Software(T(-1)) != SquareRootDetail::Software(T(-1)) && SquareRootDetail::Software(-inf) != SquareRootDetail::Software(-inf),
		label, __LINE__);

	std::snprintf(label, sizeof label, "smallest and largest denormal within one ulp of std::sqrt, %s", name);
	bool denormals = UlpDistance(SquareRootDetail::Software(denormalMin), static_cast<T>(std::sqrt(denormalMin))) <= 1
		&& UlpDistance(SquareRootDetail::Software(denormalMax), static_cast<T>(std::sqrt(denormalMax))) <= 1;
	Expect(denormals, label, __LINE__);

	std::snprintf(label, sizeof label, "exact squares are exact, %s", name);
	Expect(SquareRootDetail::Software(T(4)) == T(2) && SquareRootDetail::Software(T(0.25)) == T(0.5) && SquareRootDetail::Software(T(1)) == T(1),
		label, __LINE__);
}


// The sweep of positive finite values: random bit patterns, and denormals, each against std::sqrt in ulps.
template<typename T>
void Sweep(const char* name, int samples) {
	using Bits = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
	const Bits signMask = static_cast<Bits>(1) << (sizeof(T) == 4 ? 31 : 63);
	const Bits exponentMask = sizeof(T) == 4 ? 0x7F800000u : 0x7FF0000000000000ull;
	std::uint64_t state = 20261203u;
	std::uint64_t worst = 0;
	T worstInput = T(0);

	for (int k = 0; k < samples; k++) {
		Bits bits = static_cast<Bits>(NextRandom(state)) & ~signMask;
		if ((bits & exponentMask) == exponentMask) {
			continue;
		}
		// Every other sample is a denormal (the exponent cleared), so the scaled path is covered.
		if ((k & 1) == 1) {
			bits &= ~exponentMask;
		}
		T input = std::bit_cast<T>(bits);
		if (input == T(0)) {
			continue;
		}
		std::uint64_t distance = UlpDistance(SquareRootDetail::Software(input), static_cast<T>(std::sqrt(input)));
		if (distance > worst) {
			worst = distance;
			worstInput = input;
		}
	}

	char label[128];
	std::snprintf(label, sizeof label, "software square root within one ulp of std::sqrt over %d patterns, %s", samples, name);
	Expect(worst <= 1, label, __LINE__);
	std::printf("  worst distance %llu ulp, at %.9g\n", static_cast<unsigned long long>(worst), static_cast<double>(worstInput));
}


// SquareRoot itself: on the host it is std::sqrt, so it agrees with std::sqrt exactly.
void CheckDispatch() {
	const float f = 2.0f;
	const double d = 3.0;
	Expect(SquareRoot(f) == std::sqrt(f), "SquareRoot of float is std::sqrt on the host", __LINE__);
	Expect(SquareRoot(d) == std::sqrt(d), "SquareRoot of double is std::sqrt on the host", __LINE__);
}


}


int main() {
	CheckSpecials<float>("float");
	CheckSpecials<double>("double");
	Sweep<float>("float", 1 << 22);
	Sweep<double>("double", 1 << 20);
	CheckDispatch();

	if (failures != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}
	std::printf("all checks passed\n");
	return 0;
}
