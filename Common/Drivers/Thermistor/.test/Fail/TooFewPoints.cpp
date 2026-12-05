// expect: ThermistorTableNeedsAtLeastTwoPoints
#include <Drivers/Thermistor/Curve/Table.h>

constexpr Thermistor::Table<float, 1> table({
	{0.0f, 10000.0f}
});
