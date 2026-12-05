#include <Drivers/Thermistor/Input/Divider.h>
#include <Drivers/Thermistor/Parts/B57861S0103.h>
#include <Utilities/DataTypes.h>
#include <cstddef>


// The threshold of the design: the code of 75 degC is a constant, and the program compares a value with it. No curve code and no
// floating-point code runs at the run time.


namespace {


constexpr Thermistor::Divider<float> divider{10000.0f, Thermistor::Side::low, 0.0f, 12};
constexpr uint16 trip = divider.ToCode(Thermistor::Parts::B57861S0103.Resistance(75.0f), 12);


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	return static_cast<uint64>(trip == 0) + static_cast<uint64>(data[0]) + length;
}
