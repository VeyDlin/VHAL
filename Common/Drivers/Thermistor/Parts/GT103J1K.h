#pragma once
#include <Drivers/Thermistor/Curve/Beta.h>


namespace Thermistor::Parts {


// Littelfuse GT103J1K, R25 = 10 kOhm, curve J, B25/85 = 3977 K, rated -55 to 300 degC. The datasheet gives the Beta and the
// range but no R/T table, so the curve is the Beta of those two datasheet values.
inline constexpr Beta<float> GT103J1K{10000.0f, 3977.0f, 25.0f, -55.0f, 300.0f};


}
