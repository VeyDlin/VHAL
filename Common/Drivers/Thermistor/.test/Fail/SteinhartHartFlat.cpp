// expect: ThermistorSteinhartHartCoefficientsMustNotBeFlat
#include <Drivers/Thermistor/Curve/SteinhartHart.h>

constexpr Thermistor::SteinhartHart<float> flat{0.003f, 0.0f, 0.0f, 0.0f, 100.0f};
