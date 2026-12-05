#include <VHAL.h>
#include <Drivers/Thermistor/Curve/Beta.h>
#include <Drivers/Thermistor/Curve/SteinhartHart.h>
#include <Drivers/Thermistor/Curve/Table.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the three curves. Each curve is checked at the points it is defined by, both ways, and outside its range. The
// round trip Temperature(Resistance(t)) is checked at the ends and in the middle of the curve.


namespace {


// The relative tolerance of a resistance that a curve returns from a temperature it was given. The stored points are exact, so
// the tolerance covers the rounding of the logarithm, the exponential and the float arithmetic.
bool NearRelative(float actual, float expected) {
	return std::fabs(actual - expected) <= 1e-4f * std::fabs(expected);
}


void CheckBeta() {
	constexpr Thermistor::Beta<float> beta{10000.0f, 3977.0f, 25.0f, -55.0f, 300.0f};

	static_assert(beta.MinCelsius() == -55.0f);
	static_assert(beta.MaxCelsius() == 300.0f);

	VHAL_CHECK(beta.Resistance(25.0f).IsOk());
	VHAL_CHECK_NEAR(beta.Resistance(25.0f).Value(), 10000.0, 1e-3);
	VHAL_CHECK_NEAR(beta.Temperature(10000.0f).Value(), 25.0, 1e-4);

	const float temperatures[] = {-55.0f, -40.0f, 0.0f, 25.0f, 75.0f, 150.0f, 300.0f};
	for (float celsius : temperatures) {
		const Thermistor::Result<float> ohms = beta.Resistance(celsius);
		VHAL_CHECK(ohms.IsOk());
		if (!ohms.IsOk()) {
			continue;
		}

		const Thermistor::Result<float> roundTrip = beta.Temperature(ohms.Value());
		VHAL_CHECK(roundTrip.IsOk());
		if (roundTrip.IsOk()) {
			VHAL_CHECK_NEAR(roundTrip.Value(), celsius, 1e-3);
		}
	}

	// The resistance falls as the temperature rises.
	for (int index = 1; index < 7; index++) {
		VHAL_CHECK(beta.Resistance(temperatures[index]).Value() < beta.Resistance(temperatures[index - 1]).Value());
	}

	VHAL_CHECK_EQ(beta.Resistance(300.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(beta.Resistance(-55.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(beta.Temperature(0.0f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(beta.Temperature(beta.MaxOhms() * 2.0f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(beta.Temperature(beta.MinOhms() * 0.5f).Error(), Thermistor::Fault::outOfRange);
}


void CheckTable() {
	// The points of the curve-J table of the Geokon manual, used here as the curve's definition.
	constexpr Thermistor::Table<float, 3> table({
		{0.0f, 32650.0f},
		{25.0f, 10000.0f},
		{100.0f, 975.0f}
	});

	static_assert(table.MinCelsius() == 0.0f);
	static_assert(table.MaxCelsius() == 100.0f);
	static_assert(table.MaxOhms() == 32650.0f);
	static_assert(table.MinOhms() == 975.0f);

	VHAL_CHECK_NEAR(table.Temperature(32650.0f).Value(), 0.0, 1e-5);
	VHAL_CHECK_NEAR(table.Temperature(10000.0f).Value(), 25.0, 1e-5);
	VHAL_CHECK_NEAR(table.Temperature(975.0f).Value(), 100.0, 1e-5);

	VHAL_CHECK(NearRelative(table.Resistance(0.0f).Value(), 32650.0f));
	VHAL_CHECK(NearRelative(table.Resistance(25.0f).Value(), 10000.0f));
	VHAL_CHECK(NearRelative(table.Resistance(100.0f).Value(), 975.0f));

	// The interpolation is linear in ln R, so the geometric mean of two resistances is the middle temperature.
	const float geometricMean = std::sqrt(32650.0f * 10000.0f);
	VHAL_CHECK_NEAR(table.Temperature(geometricMean).Value(), 12.5, 1e-4);
	VHAL_CHECK_NEAR(table.Resistance(12.5f).Value(), static_cast<double>(geometricMean), static_cast<double>(geometricMean) * 1e-5);

	const float temperatures[] = {0.0f, 5.0f, 25.0f, 60.0f, 100.0f};
	for (float celsius : temperatures) {
		const float ohms = table.Resistance(celsius).Value();
		VHAL_CHECK_NEAR(table.Temperature(ohms).Value(), celsius, 1e-4);
	}

	VHAL_CHECK_EQ(table.Resistance(-0.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(table.Resistance(100.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(table.Temperature(0.0f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(table.Temperature(32651.0f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(table.Temperature(974.0f).Error(), Thermistor::Fault::outOfRange);
}


void CheckSteinhartHart() {
	// The maker is given the three points that define the curve; it must reproduce them exactly.
	constexpr Thermistor::SteinhartHart<float> curve = Thermistor::SteinhartHart<float>::FromPoints(
		{0.0f, 32650.0f},
		{25.0f, 10000.0f},
		{100.0f, 975.0f},
		0.0f,
		100.0f);

	const Thermistor::SteinhartHart<float>& sh = curve;

	VHAL_CHECK(NearRelative(sh.Resistance(0.0f).Value(), 32650.0f));
	VHAL_CHECK(NearRelative(sh.Resistance(25.0f).Value(), 10000.0f));
	VHAL_CHECK(NearRelative(sh.Resistance(100.0f).Value(), 975.0f));

	VHAL_CHECK_NEAR(sh.Temperature(32650.0f).Value(), 0.0, 1e-3);
	VHAL_CHECK_NEAR(sh.Temperature(10000.0f).Value(), 25.0, 1e-3);
	VHAL_CHECK_NEAR(sh.Temperature(975.0f).Value(), 100.0, 1e-3);

	const float temperatures[] = {0.0f, 10.0f, 25.0f, 50.0f, 75.0f, 100.0f};
	for (float celsius : temperatures) {
		const float ohms = sh.Resistance(celsius).Value();
		VHAL_CHECK_NEAR(sh.Temperature(ohms).Value(), celsius, 1e-3);
	}

	VHAL_CHECK_EQ(sh.Resistance(-0.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(sh.Resistance(100.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(sh.Temperature(0.0f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(sh.Temperature(40000.0f).Error(), Thermistor::Fault::outOfRange);

	// A negative cubic coefficient takes the three-real-root branch of the inverse.
	constexpr Thermistor::SteinhartHart<float> negativeCubic{0.0012f, 0.00023f, -1.0e-7f, 0.0f, 100.0f};
	const float negativeTemperatures[] = {10.0f, 50.0f, 90.0f};
	for (float celsius : negativeTemperatures) {
		const float ohms = negativeCubic.Resistance(celsius).Value();
		const Thermistor::Result<float> roundTrip = negativeCubic.Temperature(ohms);
		VHAL_CHECK(roundTrip.IsOk());
		if (roundTrip.IsOk()) {
			VHAL_CHECK_NEAR(roundTrip.Value(), celsius, 1e-2);
		}
	}
}


}


int main() {
	CheckBeta();
	CheckTable();
	CheckSteinhartHart();
	return VhalCheck::Finish("TestCurves");
}
