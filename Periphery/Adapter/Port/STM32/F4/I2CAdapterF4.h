#pragma once
#include <Adapter/Port/STM32/Common/I2CAdapterI2c.h>


using AI2C = class I2CAdapterF4;


// The errata constants of the STM32F4 (ES0287 Rev 6, section 2.9):
//   2.9.1  a bus error alone in controller mode is spurious; it is cleared and the transfer goes on
//   2.9.4  standard mode above 88 kHz can violate Tsu;sta, so standard mode is limited to 88 kHz
struct I2cFamilyF4 {
	static constexpr uint32 standardModeMaxHz = 88000;
	static constexpr bool spuriousBusErrorIgnored = true;
};


// I2C master on the STM32F4 peripheral. The shared I2C v1 adapter does the work with the F4 constants above.
class I2CAdapterF4 : public I2CAdapterI2c<I2cFamilyF4> {
public:
	I2CAdapterF4() = default;
	I2CAdapterF4(I2C_TypeDef *i2c, uint32 busClockHz):I2CAdapterI2c(i2c, busClockHz) { }
};
