#include <VHAL.h>
#include <Drivers/Thermistor/Input/Divider.h>
#include <Drivers/Thermistor/Parts/B57861S0103.h>
#include <Drivers/Thermistor/Read.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the divider model. The full code range of both sides is round-tripped, with and without a series resistor; the
// endpoints are the open and short flags; a zero or negative reference, an out-of-range code or a zero-width code field is
// refused. Read is checked over a part, with a valid code and with the open endpoint.


namespace {


constexpr float supply = 3.3f;
constexpr uint16 maxCode12 = 4095;


void CheckVoltageDivision() {
	const Thermistor::Divider<float> low{10000.0f, Thermistor::Side::low, 0.0f, 12};
	const Thermistor::Divider<float> high{10000.0f, Thermistor::Side::high, 0.0f, 12};

	VHAL_CHECK_NEAR(low.FromVoltage(supply / 2.0f, supply).Value(), 10000.0, 1e-2);
	VHAL_CHECK_NEAR(high.FromVoltage(supply / 2.0f, supply).Value(), 10000.0, 1e-2);
	VHAL_CHECK_NEAR(low.ToVoltage(10000.0f, supply).Value(), supply / 2.0, 1e-5);
	VHAL_CHECK_NEAR(high.ToVoltage(10000.0f, supply).Value(), supply / 2.0, 1e-5);

	const Thermistor::Divider<float> lowSeries{10000.0f, Thermistor::Side::low, 1000.0f, 12};
	const Thermistor::Divider<float> highSeries{10000.0f, Thermistor::Side::high, 1000.0f, 12};

	for (float ohms : {100.0f, 1000.0f, 10000.0f, 100000.0f}) {
		for (const Thermistor::Divider<float>* divider : {&lowSeries, &highSeries}) {
			const Thermistor::Result<float> volts = divider->ToVoltage(ohms, supply);
			VHAL_CHECK(volts.IsOk());
			if (!volts.IsOk()) {
				continue;
			}

			const Thermistor::Result<float> back = divider->FromVoltage(volts.Value(), supply);
			VHAL_CHECK(back.IsOk());
			if (back.IsOk()) {
				VHAL_CHECK_NEAR(back.Value(), ohms, ohms * 1e-4);
			}
		}
	}
}


void CheckFullCodeRange(Thermistor::Side side, float series) {
	const Thermistor::Divider<float> divider{10000.0f, side, series, 12};

	for (uint16 code = 1; code < maxCode12; code++) {
		const Thermistor::Result<float> ohms = divider.FromCode(code, 12);
		if (ohms.IsErr()) {
			// With a series resistor a code near zero puts the branch below the series resistor, which is a short.
			VHAL_CHECK_EQ(ohms.Error(), Thermistor::Fault::shorted);
			continue;
		}

		const Thermistor::Result<uint16> back = divider.ToCode(ohms.Value(), 12);
		VHAL_CHECK(back.IsOk());
		if (!back.IsOk()) {
			continue;
		}

		const int difference = static_cast<int>(back.Value()) - static_cast<int>(code);
		VHAL_CHECK(difference >= -1 && difference <= 1);
	}
}


void CheckOpenAndShort() {
	const Thermistor::Divider<float> low{10000.0f, Thermistor::Side::low, 0.0f, 12};
	const Thermistor::Divider<float> high{10000.0f, Thermistor::Side::high, 0.0f, 12};

	VHAL_CHECK_EQ(low.FromVoltage(0.0f, supply).Error(), Thermistor::Fault::shorted);
	VHAL_CHECK_EQ(low.FromVoltage(supply, supply).Error(), Thermistor::Fault::open);
	VHAL_CHECK_EQ(high.FromVoltage(0.0f, supply).Error(), Thermistor::Fault::open);
	VHAL_CHECK_EQ(high.FromVoltage(supply, supply).Error(), Thermistor::Fault::shorted);

	VHAL_CHECK_EQ(low.FromCode(0, 12).Error(), Thermistor::Fault::shorted);
	VHAL_CHECK_EQ(low.FromCode(maxCode12, 12).Error(), Thermistor::Fault::open);
	VHAL_CHECK_EQ(high.FromCode(0, 12).Error(), Thermistor::Fault::open);
	VHAL_CHECK_EQ(high.FromCode(maxCode12, 12).Error(), Thermistor::Fault::shorted);

	// A shorted thermistor behind a series resistor still divides: the node reads the series resistor's share.
	const Thermistor::Divider<float> lowSeries{10000.0f, Thermistor::Side::low, 1000.0f, 12};
	const float shortedVolts = supply * 1000.0f / 11000.0f;
	VHAL_CHECK_EQ(lowSeries.FromVoltage(shortedVolts, supply).Error(), Thermistor::Fault::shorted);

	VHAL_CHECK_EQ(low.ToVoltage(0.0f, supply).Error(), Thermistor::Fault::shorted);
	VHAL_CHECK_EQ(low.ToVoltage(std::numeric_limits<float>::infinity(), supply).Error(), Thermistor::Fault::open);
	VHAL_CHECK_EQ(low.ToCode(0.0f, 12).Error(), Thermistor::Fault::shorted);
	VHAL_CHECK_EQ(low.ToCode(std::numeric_limits<float>::infinity(), 12).Error(), Thermistor::Fault::open);
}


void CheckRefusals() {
	const Thermistor::Divider<float> divider{10000.0f, Thermistor::Side::low, 0.0f, 12};

	VHAL_CHECK_EQ(divider.FromVoltage(1.0f, 0.0f).Error(), Thermistor::Fault::zeroReference);
	VHAL_CHECK_EQ(divider.FromVoltage(1.0f, -1.0f).Error(), Thermistor::Fault::zeroReference);
	VHAL_CHECK_EQ(divider.ToVoltage(10000.0f, 0.0f).Error(), Thermistor::Fault::zeroReference);

	VHAL_CHECK_EQ(divider.FromVoltage(-0.1f, supply).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(divider.FromVoltage(supply + 0.1f, supply).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(divider.FromVoltage(std::numeric_limits<float>::quiet_NaN(), supply).Error(), Thermistor::Fault::invalidInput);
	VHAL_CHECK_EQ(divider.FromCode(static_cast<uint16>(maxCode12 + 1), 12).Error(), Thermistor::Fault::outOfRange);
	VHAL_CHECK_EQ(divider.FromCode(1, 0).Error(), Thermistor::Fault::invalidInput);
	VHAL_CHECK_EQ(divider.ToCode(10000.0f, 17).Error(), Thermistor::Fault::invalidInput);
}


void CheckRead() {
	constexpr Thermistor::Divider<float> divider{10000.0f, Thermistor::Side::low, 0.0f, 12};

	const float ohms = Thermistor::Parts::B57861S0103.Resistance(25.0f).Value();
	const uint16 code = divider.ToCode(ohms, 12).Value();

	const Thermistor::Result<float> celsius = Thermistor::Read(Thermistor::Parts::B57861S0103, divider, code);
	VHAL_CHECK(celsius.IsOk());
	if (celsius.IsOk()) {
		VHAL_CHECK_NEAR(celsius.Value(), 25.0, 0.05);
	}

	const Thermistor::Result<float> withBits = Thermistor::Read(Thermistor::Parts::B57861S0103, divider, code, 12);
	VHAL_CHECK(withBits.IsOk());
	if (withBits.IsOk()) {
		VHAL_CHECK_NEAR(withBits.Value(), 25.0, 0.05);
	}

	VHAL_CHECK_EQ(Thermistor::Read(Thermistor::Parts::B57861S0103, divider, maxCode12).Error(), Thermistor::Fault::open);
	VHAL_CHECK_EQ(Thermistor::Read(Thermistor::Parts::B57861S0103, divider, 0).Error(), Thermistor::Fault::shorted);
}


}


int main() {
	CheckVoltageDivision();
	CheckFullCodeRange(Thermistor::Side::low, 0.0f);
	CheckFullCodeRange(Thermistor::Side::high, 0.0f);
	CheckFullCodeRange(Thermistor::Side::low, 1000.0f);
	CheckFullCodeRange(Thermistor::Side::high, 1000.0f);
	CheckOpenAndShort();
	CheckRefusals();
	CheckRead();
	return VhalCheck::Finish("TestDivider");
}
