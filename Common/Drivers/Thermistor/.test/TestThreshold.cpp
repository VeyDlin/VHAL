#include <VHAL.h>
#include <Drivers/Thermistor/Input/Divider.h>
#include <Drivers/Thermistor/Parts/B57861S0103.h>
#include <Drivers/Thermistor/Parts/GT103J1K.h>
#include <VhalCheck.h>


// Host tests of the compile-time threshold. The exact expression of the design compiles as a constant, and the constant equals
// the code that the same divider gives at run time. The 25 degC point of the B57861S0103 part is a table point of 10 kOhm, so a
// 10 kOhm pull-up gives half of full scale, 2048 of 4095, which is fixed here as the invariant.


namespace {


constexpr Thermistor::Divider<float> divider{10000.0f, Thermistor::Side::low, 0.0f, 12};
constexpr uint16 trip = divider.ToCode(Thermistor::Parts::B57861S0103.Resistance(75.0f), 12);
constexpr uint16 trip25 = divider.ToCode(Thermistor::Parts::B57861S0103.Resistance(25.0f), 12);
constexpr uint16 tripBeta = divider.ToCode(Thermistor::Parts::GT103J1K.Resistance(75.0f), 12);

static_assert(trip25 == 2048, "The 10 kOhm table point at 25 degC must give half of the 12-bit full scale");
static_assert(trip > 0 && trip < 4095, "The 75 degC threshold must lie inside the code range");


void CheckThreshold() {
	const uint16 runtime = divider.ToCode(Thermistor::Parts::B57861S0103.Resistance(75.0f).Value(), 12).Value();
	VHAL_CHECK_EQ(trip, runtime);

	const uint16 runtimeBeta = divider.ToCode(Thermistor::Parts::GT103J1K.Resistance(75.0f).Value(), 12).Value();
	VHAL_CHECK_EQ(tripBeta, runtimeBeta);
}


}


int main() {
	CheckThreshold();
	return VhalCheck::Finish("TestThreshold");
}
