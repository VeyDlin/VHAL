#include <Drivers/Thermistor/Parts/GT103J1K.h>
#include <Utilities/DataTypes.h>
#include <cstddef>


// One Beta read: a resistance from the data, the temperature of the GT103J1K Beta curve, and a value that depends on both.


uint64 SizeRun(const uint8* data, std::size_t length) {
	const float ohms = static_cast<float>(data[0]) * 100.0f + 1000.0f;
	const Thermistor::Result<float> celsius = Thermistor::Parts::GT103J1K.Temperature(ohms);
	return static_cast<uint64>(celsius.IsOk())
		+ static_cast<uint64>(celsius.ValueOr(-273.0f) > 0.0f)
		+ length;
}
