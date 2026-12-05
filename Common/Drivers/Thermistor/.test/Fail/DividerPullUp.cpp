// expect: ThermistorDividerPullUpMustBePositive
#include <Drivers/Thermistor/Input/Divider.h>

constexpr Thermistor::Divider<float> divider{0.0f, Thermistor::Side::low};
