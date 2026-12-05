// expect: ThermistorBetaRangeMustIncrease
#include <Drivers/Thermistor/Curve/Beta.h>

constexpr Thermistor::Beta<float> beta{10000.0f, 3977.0f, 25.0f, 100.0f, 0.0f};
