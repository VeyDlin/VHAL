#pragma once
#include <Adapter/I2CAdapter.h>
#include "stm32g0xx_ll_i2c.h"
#include <Adapter/Port/STM32/Common/I2CV2.h>


// The STM32G0 I2C v2 port. The register code is in Common/I2CV2.h. The G0 supplies the kernel clock of its timing table: HSI16,
// 16 MHz, with PRESC = 0 (62.5 ns tick). The values are those of the G4 port, which uses the same I2C v2 peripheral.
//   Fast (400 kHz):     SCLL 25, SCLH 13, SCLDEL 3, SDADEL 2 -> TIMINGR 0x00320D19
//   Standard (100 kHz): SCLL 79, SCLH 79, SCLDEL 3, SDADEL 2 -> TIMINGR 0x00324F4F
struct I2CV2FamilyG0 {
	static constexpr uint32 HsiClockHz = 16000000;
	static constexpr uint32 TimingStandard16MHz = 0x00324F4F;
	static constexpr uint32 TimingFast16MHz = 0x00320D19;
};


using I2CAdapterG0 = I2CV2<I2CV2FamilyG0>;


using AI2C = I2CAdapterG0;
