#include <Utilities/Math/Finite.h>
#include <VhalCheck.h>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>


// Host checks of IsFinite, the exponent-bit test of Finite.h: it must agree with std::isfinite for every value it is given. The specials
// are checked at compile time too, since the test is a constant expression. The sweep covers the bit patterns of a fixed-seed generator
// for float and for double, and every exponent with a few mantissas.


namespace {


// A fixed-seed generator, so the sweep is the same on every run.
std::uint64_t NextBits(std::uint64_t& state) {
	state = state * 6364136223846793005ull + 1442695040888963407ull;
	return state;
}


template<typename T>
void CheckAgainstLibrary(T value) {
	VHAL_CHECK(IsFinite(value) == std::isfinite(value));
}


void CheckSpecials() {
	VHAL_CHECK(IsFinite(0.0f));
	VHAL_CHECK(IsFinite(-0.0f));
	VHAL_CHECK(IsFinite(std::numeric_limits<float>::denorm_min()));
	VHAL_CHECK(IsFinite(std::numeric_limits<float>::max()));
	VHAL_CHECK(!IsFinite(std::numeric_limits<float>::infinity()));
	VHAL_CHECK(!IsFinite(-std::numeric_limits<float>::infinity()));
	VHAL_CHECK(!IsFinite(std::numeric_limits<float>::quiet_NaN()));

	VHAL_CHECK(IsFinite(0.0));
	VHAL_CHECK(IsFinite(-0.0));
	VHAL_CHECK(IsFinite(std::numeric_limits<double>::denorm_min()));
	VHAL_CHECK(IsFinite(std::numeric_limits<double>::max()));
	VHAL_CHECK(!IsFinite(std::numeric_limits<double>::infinity()));
	VHAL_CHECK(!IsFinite(-std::numeric_limits<double>::infinity()));
	VHAL_CHECK(!IsFinite(std::numeric_limits<double>::quiet_NaN()));
	VHAL_CHECK(!IsFinite(std::numeric_limits<double>::signaling_NaN()));
}


void CheckSweep() {
	std::uint64_t state = 0x5EEDull;
	for (std::uint32_t index = 0; index < (1u << 18); index++) {
		CheckAgainstLibrary(std::bit_cast<float>(static_cast<std::uint32_t>(NextBits(state) >> 32)));
		CheckAgainstLibrary(std::bit_cast<double>(NextBits(state)));
	}

	// Every exponent, with a zero, a one and an all-ones mantissa.
	for (std::uint32_t exponent = 0; exponent < 256; exponent++) {
		for (std::uint32_t mantissa : { 0u, 1u, 0x400000u, 0x7FFFFFu }) {
			CheckAgainstLibrary(std::bit_cast<float>((exponent << 23) | mantissa));
			CheckAgainstLibrary(std::bit_cast<float>((1u << 31) | (exponent << 23) | mantissa));
		}
	}

	for (std::uint64_t exponent = 0; exponent < 2048; exponent++) {
		for (std::uint64_t mantissa : { 0ull, 1ull, 0x8000000000000ull, 0xFFFFFFFFFFFFFull }) {
			CheckAgainstLibrary(std::bit_cast<double>((exponent << 52) | mantissa));
			CheckAgainstLibrary(std::bit_cast<double>((1ull << 63) | (exponent << 52) | mantissa));
		}
	}
}


}


// The same results as a constant expression: the test is evaluated at compile time for the specials.
static_assert(IsFinite(1.0f) && IsFinite(-0.0f) && IsFinite(std::numeric_limits<float>::max()));
static_assert(!IsFinite(std::numeric_limits<float>::infinity()) && !IsFinite(std::numeric_limits<float>::quiet_NaN()));
static_assert(IsFinite(1.0) && IsFinite(-0.0) && IsFinite(std::numeric_limits<double>::max()));
static_assert(!IsFinite(std::numeric_limits<double>::infinity()) && !IsFinite(std::numeric_limits<double>::quiet_NaN()));


int main() {
	CheckSpecials();
	CheckSweep();
	return VhalCheck::Finish("Finite");
}
