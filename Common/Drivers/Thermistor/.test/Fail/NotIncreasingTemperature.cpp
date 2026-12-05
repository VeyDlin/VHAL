// expect: ThermistorTableTemperaturesMustIncrease
#include <Drivers/Thermistor/Curve/Table.h>

constexpr Thermistor::Table<float, 3> table({
	{0.0f, 10000.0f},
	{0.0f, 5000.0f},
	{50.0f, 1000.0f}
});
