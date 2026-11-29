#include <Utilities/Math/IQMath/IQ.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstdint>
#include <limits>


// Host tests of the wide forms of IQ (WideMultiply, WideScale, WideDivide, FromWide). A wide value is a 64-bit raw value of the scale Q.
// The saturating operators are checked as they were: operator* of 1.44 and 100 in iq24 gives the range limit, and the wide product is 144.
//
// Bounds: each wide form rounds to nearest with ties away from zero, so its result is within half a unit of the exact raw value. The
// products here are exact in raw units, so the checks compare raw values for equality, except where a value is shown rounded.


namespace {


using Value = IQ<24>;


void CheckWideProductBeyondRange() {
	const Value kp = Value::FromFloat(1.44f);
	const Value error = Value::FromFloat(100.0f);

	// The saturating product is the range limit (128). The wide product of the raw values is exact: 100 times the raw value of kp, since
	// the raw value of 100 is 100 * 2^24.
	VHAL_CHECK_EQ((kp * error).raw, std::numeric_limits<int32_t>::max());
	VHAL_CHECK_EQ(kp.WideMultiply(error), static_cast<int64_t>(kp.raw) * 100);
}


// WideScaleExact is WideScale without the division: they agree on every value inside the range of the clamp (2^32 - 1), the
// coefficients of IQ24 and IQ16, and the ties, which both round away from zero. Checked at each value and coefficient pair below.
void CheckWideScaleExact() {
	const Value half = Value::FromFloat(0.5f);
	const Value negativeHalf = Value::FromFloat(-0.5f);
	const Value threeQuarters = Value::FromFloat(0.75f);
	const Value tiny = Value::FromRaw(1);
	const Value coefficients[4] = {half, negativeHalf, threeQuarters, tiny};
	const int64_t values[8] = {0, 1, -1, 3, -3, 100 * 16777216LL, -72 * 16777216LL, 4294967290LL};

	bool agree = true;
	for (const Value& coefficient : coefficients) {
		for (int64_t value : values) {
			agree = agree && Value::WideScaleExact(value, coefficient) == Value::WideScale(value, coefficient);
		}
	}
	VHAL_CHECK_EQ(agree ? 1 : 0, 1);
}


void CheckWideScale() {
	// 100 (a wide value, raw 100 * 2^24, inside the int32 range) times 0.5 is 50.
	const int64_t wide = static_cast<int64_t>(100) * 16777216;
	VHAL_CHECK_EQ(Value::WideScale(wide, Value::FromFloat(0.5f)), static_cast<int64_t>(50) * 16777216);

	// 144 (raw 144 * 2^24) is inside the limit for a coefficient of 2^23 (2^39), so it is not clamped: 144 times 0.5 is 72.
	const int64_t beyond = static_cast<int64_t>(144) * 16777216;
	VHAL_CHECK_EQ(Value::WideScale(beyond, Value::FromFloat(0.5f)), static_cast<int64_t>(72) * 16777216);

	// Negative values round away from zero: -1 LSB times 0.5 is -0.5 LSB, which is -1 LSB.
	VHAL_CHECK_EQ(Value::WideScale(-1, Value::FromFloat(0.5f)), static_cast<int64_t>(-1));
	VHAL_CHECK_EQ(Value::WideScale(1, Value::FromFloat(0.5f)), static_cast<int64_t>(1));
}


void CheckWideDivide() {
	// 0.25 divided by 2.0 is 0.125.
	VHAL_CHECK_EQ(Value::WideDivide(static_cast<int64_t>(1) << 22, Value::FromFloat(2.0f)), static_cast<int64_t>(1) << 21);

	// 2 LSB divided by 3.0 is 0.67 LSB, which rounds to 1 LSB; 1 LSB divided by 3.0 is 0.33 LSB, which rounds to 0.
	VHAL_CHECK_EQ(Value::WideDivide(2, Value::FromFloat(3.0f)), static_cast<int64_t>(1));
	VHAL_CHECK_EQ(Value::WideDivide(1, Value::FromFloat(3.0f)), static_cast<int64_t>(0));

	// A quotient beyond the range is kept wide: 200 divided by 0.5 is 400, beyond 128.
	const int64_t two = static_cast<int64_t>(200) * 16777216;
	VHAL_CHECK_EQ(Value::WideDivide(two, Value::FromFloat(0.5f)), static_cast<int64_t>(400) * 16777216);

	// A zero divisor gives the largest wide value of the sign of the numerator.
	VHAL_CHECK_EQ(Value::WideDivide(5, Value::FromRaw(0)), std::numeric_limits<int64_t>::max());
	VHAL_CHECK_EQ(Value::WideDivide(-5, Value::FromRaw(0)), std::numeric_limits<int64_t>::min());
	VHAL_CHECK_EQ(Value::WideDivide(0, Value::FromRaw(0)), static_cast<int64_t>(0));
}


// The inputs beyond the ranges of the helpers are clamped first: WideScale to the int32 range, WideDivide to +-2^(62 - Q). At the extreme
// values of int64 the clamp is the only change, so the results are the clamped ones and nothing overflows.
void CheckWideInputsAreClamped() {
	// WideScale(-2^31 + 1, 0.5) is -2^30 (the rounded product -(2^31 - 1) * 2^23 / 2^24 is -2^30 after the tie is rounded away).
	// For a coefficient of 2^23 the limit is 2^62 / 2^23 = 2^39, so the extremes give +-2^39 * 2^23 / 2^24 = +-2^38.
	VHAL_CHECK_EQ(Value::WideScale(std::numeric_limits<int64_t>::min(), Value::FromFloat(0.5f)), -(static_cast<int64_t>(1) << 38));
	VHAL_CHECK_EQ(Value::WideScale(std::numeric_limits<int64_t>::max(), Value::FromFloat(0.5f)), static_cast<int64_t>(1) << 38);

	// WideDivide of the extreme values by 1.0 is the clamp +-2^(62 - 24) = +-2^38.
	VHAL_CHECK_EQ(Value::WideDivide(std::numeric_limits<int64_t>::min(), Value::FromFloat(1.0f)), -(static_cast<int64_t>(1) << 38));
	VHAL_CHECK_EQ(Value::WideDivide(std::numeric_limits<int64_t>::max(), Value::FromFloat(1.0f)), static_cast<int64_t>(1) << 38);
}


// The ties of the wide forms. WideMultiply rounds a tie toward +infinity, as operator* does: 1 LSB times half is a tie that rounds to 1
// and -1 LSB times half is a tie that rounds to 0. WideScale rounds a tie away from zero: -1 LSB times half is -1, and 1 LSB times a
// negative half is -1.
void CheckNegativeTies() {
	const Value half = Value::FromRaw(1 << 23);
	const Value negativeHalf = Value::FromRaw(-(1 << 23));
	VHAL_CHECK_EQ(Value::FromRaw(1).WideMultiply(half), static_cast<int64_t>(1));
	VHAL_CHECK_EQ(Value::FromRaw(-1).WideMultiply(half), static_cast<int64_t>(0));
	VHAL_CHECK_EQ(Value::FromRaw(1).WideMultiply(negativeHalf), static_cast<int64_t>(0));
	VHAL_CHECK_EQ(Value::WideScale(-1, half), static_cast<int64_t>(-1));
	VHAL_CHECK_EQ(Value::WideScale(1, negativeHalf), static_cast<int64_t>(-1));
}


// A realistic excess is not clamped by WideScale: an excess of -996 (a saturation of a term beyond the output limit, in iq24 units) times
// Kb Ts = 0.005 is exact in raw units: -996 times the raw value of 0.005 (the product of integers).
void CheckRealisticScaleIsExact() {
	const Value coefficient = Value::FromFloat(0.005f);
	const int64_t excess = static_cast<int64_t>(-996) * (int64_t(1) << 24);
	VHAL_CHECK_EQ(Value::WideScale(excess, coefficient), static_cast<int64_t>(-996) * coefficient.raw);
}


void CheckFromWideSaturatesOnce() {
	VHAL_CHECK_NEAR(Value::FromWide(static_cast<int64_t>(144) * 16777216 - 100 * 16777216).ToFloat(), 44.0, 1e-6);
	VHAL_CHECK_EQ(Value::FromWide(static_cast<int64_t>(1) << 40).raw, std::numeric_limits<int32_t>::max());
	VHAL_CHECK_EQ(Value::FromWide(-(static_cast<int64_t>(1) << 40)).raw, std::numeric_limits<int32_t>::min());
}


}


int main() {
	CheckWideProductBeyondRange();
	CheckWideScale();
	CheckWideScaleExact();
	CheckWideDivide();
	CheckWideInputsAreClamped();
	CheckNegativeTies();
	CheckRealisticScaleIsExact();
	CheckFromWideSaturatesOnce();
	return VhalCheck::Finish("TestIQWide");
}
