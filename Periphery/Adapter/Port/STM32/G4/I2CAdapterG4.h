#pragma once
#include <Adapter/I2CAdapter.h>
#include "stm32g4xx_ll_i2c.h"
#include <Adapter/Port/STM32/Common/I2CV2.h>


// The STM32G4 I2C v2 port. The register code is in Common/I2CV2.h, and the TIMINGR value is computed there from the kernel clock.
// The G4 supplies the analog filter delay of its datasheet (STM32G431 datasheet, Table 82: tAF from 50 ns to 90 ns).
struct I2CV2FamilyG4 {
	static constexpr std::uint32_t AnalogFilterMinNs = 50;
	static constexpr std::uint32_t AnalogFilterMaxNs = 90;
};


using I2CAdapterG4 = I2CV2<I2CV2FamilyG4>;


using AI2C = I2CAdapterG4;
