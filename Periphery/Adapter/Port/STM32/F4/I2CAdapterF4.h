#pragma once
#include <Adapter/Port/STM32/Common/I2CAdapterI2c.h>


using AI2C = class I2CAdapterF4;


// I2C master on the STM32F4 peripheral. The shared I2C v1 adapter does the work; the F4 uses the speed as it is set.
class I2CAdapterF4 : public I2CAdapterI2c {
public:
	I2CAdapterF4() = default;
	I2CAdapterF4(I2C_TypeDef *i2c, uint32 busClockHz):I2CAdapterI2c(i2c, busClockHz) { }
};
