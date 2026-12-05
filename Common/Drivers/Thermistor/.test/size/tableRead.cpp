#include <Drivers/Thermistor/Parts/B57861S0103.h>
#include <Utilities/DataTypes.h>
#include <cstddef>


// One table read: a resistance from the data, the temperature of the B57861S0103 table, and a value that depends on both. The
// table itself is part of what the row measures.


uint64 SizeRun(const uint8* data, std::size_t length) {
	const float ohms = static_cast<float>(data[0]) * 100.0f + 1000.0f;
	const Thermistor::Result<float> celsius = Thermistor::Parts::B57861S0103.Temperature(ohms);
	return static_cast<uint64>(celsius.IsOk())
		+ static_cast<uint64>(celsius.ValueOr(-273.0f) > 0.0f)
		+ length;
}
