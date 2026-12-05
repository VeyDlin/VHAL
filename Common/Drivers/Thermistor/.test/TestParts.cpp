#include <VHAL.h>
#include <Drivers/Thermistor/Parts/B57541G1103F000.h>
#include <Drivers/Thermistor/Parts/B57861S0103.h>
#include <Drivers/Thermistor/Parts/GT103J1K.h>
#include <Drivers/Thermistor/Parts/NTCSP163JF103FT1S.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the four part constants against their datasheet points.
//
// B57541G1103F000: TDK B57541G1 datasheet, R/T curve 8307 (B25/100 = 3492 K), pages 7 and 8, ratios multiplied by R25 = 10 kOhm.
// B57861S0103: EPCOS B57861S datasheet, R/T curve 8016 (B25/100 = 3988 K), page 6, ratios multiplied by R25 = 10 kOhm.
// NTCSP163JF103FT1S: TDK datasheet, the 1 degC step data linked from it, nominal column, R25 = 10 kOhm, -40 to 150 degC.
// GT103J1K: Littelfuse GT series datasheet, R25 = 10 kOhm, B25/85 = 3977 K, curve J, -55 to 300 degC; the curve is the Beta.


namespace {


bool NearRelative(float actual, float expected) {
	return std::fabs(actual - expected) <= 1e-4f * std::fabs(expected);
}


void CheckPoint(const Thermistor::Table<float, 62>& part, float celsius, float ohms) {
	const Thermistor::Result<float> resistance = part.Resistance(celsius);
	VHAL_CHECK(resistance.IsOk());
	if (resistance.IsOk()) {
		VHAL_CHECK(NearRelative(resistance.Value(), ohms));
	}

	const Thermistor::Result<float> temperature = part.Temperature(ohms);
	VHAL_CHECK(temperature.IsOk());
	if (temperature.IsOk()) {
		VHAL_CHECK_NEAR(temperature.Value(), celsius, 1e-3);
	}
}


void CheckPoint(const Thermistor::Table<float, 43>& part, float celsius, float ohms) {
	const Thermistor::Result<float> resistance = part.Resistance(celsius);
	VHAL_CHECK(resistance.IsOk());
	if (resistance.IsOk()) {
		VHAL_CHECK(NearRelative(resistance.Value(), ohms));
	}

	const Thermistor::Result<float> temperature = part.Temperature(ohms);
	VHAL_CHECK(temperature.IsOk());
	if (temperature.IsOk()) {
		VHAL_CHECK_NEAR(temperature.Value(), celsius, 1e-3);
	}
}


void CheckPoint(const Thermistor::Table<float, 191>& part, float celsius, float ohms) {
	const Thermistor::Result<float> resistance = part.Resistance(celsius);
	VHAL_CHECK(resistance.IsOk());
	if (resistance.IsOk()) {
		VHAL_CHECK(NearRelative(resistance.Value(), ohms));
	}

	const Thermistor::Result<float> temperature = part.Temperature(ohms);
	VHAL_CHECK(temperature.IsOk());
	if (temperature.IsOk()) {
		VHAL_CHECK_NEAR(temperature.Value(), celsius, 1e-3);
	}
}


void CheckB57541G1103F000() {
	constexpr const Thermistor::Table<float, 62>& part = Thermistor::Parts::B57541G1103F000;

	CheckPoint(part, -55.0f, 526240.0f);
	CheckPoint(part, -40.0f, 211940.0f);
	CheckPoint(part, 0.0f, 28024.0f);
	CheckPoint(part, 25.0f, 10000.0f);
	CheckPoint(part, 100.0f, 949.73f);
	CheckPoint(part, 150.0f, 301.66f);
	CheckPoint(part, 250.0f, 56.316f);

	VHAL_CHECK_EQ(part.Resistance(-55.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(part.Resistance(250.5f).Error(), Thermistor::Fault::outOfRange);
}


void CheckB57861S0103() {
	constexpr const Thermistor::Table<float, 43>& part = Thermistor::Parts::B57861S0103;

	CheckPoint(part, -55.0f, 963000.0f);
	CheckPoint(part, -40.0f, 336500.0f);
	CheckPoint(part, 0.0f, 32650.0f);
	CheckPoint(part, 25.0f, 10000.0f);
	CheckPoint(part, 85.0f, 1072.0f);
	CheckPoint(part, 155.0f, 165.3f);

	VHAL_CHECK_EQ(part.Resistance(-55.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(part.Resistance(155.5f).Error(), Thermistor::Fault::outOfRange);
}


void CheckNTCSP163JF103FT1S() {
	constexpr const Thermistor::Table<float, 191>& part = Thermistor::Parts::NTCSP163JF103FT1S;

	CheckPoint(part, -40.0f, 188500.0f);
	CheckPoint(part, 0.0f, 27280.0f);
	CheckPoint(part, 25.0f, 10000.0f);
	CheckPoint(part, 85.0f, 1451.0f);
	CheckPoint(part, 150.0f, 313.0f);

	VHAL_CHECK_EQ(part.Resistance(-40.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(part.Resistance(150.5f).Error(), Thermistor::Fault::outOfRange);
}


void CheckGT103J1K() {
	constexpr const Thermistor::Beta<float>& part = Thermistor::Parts::GT103J1K;

	VHAL_CHECK_NEAR(part.Resistance(25.0f).Value(), 10000.0, 1e-3);

	// The datasheet states B25/85 = 3977 K; recover it from the curve's own 25 and 85 degC points.
	const float r25 = part.Resistance(25.0f).Value();
	const float r85 = part.Resistance(85.0f).Value();
	const float beta = std::log(r85 / r25) / (1.0f / (85.0f + 273.15f) - 1.0f / (25.0f + 273.15f));
	VHAL_CHECK_NEAR(beta, 3977.0, 0.01);

	const float temperatures[] = {-55.0f, -40.0f, 0.0f, 25.0f, 75.0f, 150.0f, 250.0f, 300.0f};
	for (float celsius : temperatures) {
		const float ohms = part.Resistance(celsius).Value();
		VHAL_CHECK_NEAR(part.Temperature(ohms).Value(), celsius, 1e-3);
	}

	VHAL_CHECK_EQ(part.Resistance(-55.5f).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(part.Resistance(300.5f).Error(), Thermistor::Fault::outOfRange);
}


}


int main() {
	CheckB57541G1103F000();
	CheckB57861S0103();
	CheckNTCSP163JF103FT1S();
	CheckGT103J1K();
	return VhalCheck::Finish("TestParts");
}
