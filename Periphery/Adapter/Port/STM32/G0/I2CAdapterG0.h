#pragma once
#include <Adapter/I2CAdapter.h>
#include "stm32g0xx_ll_i2c.h"
#include <Adapter/Port/STM32/Common/I2CV2.h>


// The STM32G0 I2C v2 port. The register code is in Common/I2CV2.h, and the TIMINGR value is computed there from the kernel clock.
// The G0 supplies the analog filter delay of its datasheet (STM32G071 datasheet, the tAF row of the I2C characteristics: 50 ns to
// 260 ns).
struct I2CV2FamilyG0 {
	static constexpr std::uint32_t AnalogFilterMinNs = 50;
	static constexpr std::uint32_t AnalogFilterMaxNs = 260;
};


using I2CAdapterG0 = I2CV2<I2CV2FamilyG0>;


using AI2C = I2CAdapterG0;
