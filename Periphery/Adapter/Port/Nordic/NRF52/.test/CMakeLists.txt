# Host tests of the nRF52 port's pure rules: the TIMER and RTC prescalers, the tick conversions, the 24-bit RTC counter and the software
# calendar of the RTC (ClockMathNRF52.h, RtcCalendarNRF52.h), the SAADC conversion (Helper/SaadcConversion.h), and the NVMC region and
# sector map (Helper/NvmcRegion.h), and the TWIS slave's callback order and hold (Helper/TwisSlaveSequence.h). The adapters themselves need
# the MDK of the chip, so they are built for the target only (the NRF52840
# demo folder). The helper headers have no register access and are compiled alone, with the warnings of the device flags.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/ClockMathNRF52.h"
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/RtcCalendarNRF52.h"
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/Helper/SaadcConversion.h"
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/Helper/NvmcRegion.h"
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/Helper/TwisSlaveSequence.h"
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

# Compile checks of the nRF52 UART and I2C adapter headers. They include the nRF52840 MDK and the CMSIS core, which the host compiler cannot
# read (the core needs the ARM header of the intrinsics), so the check runs with the ARM compiler. It needs the Drivers submodules of this
# port: without them, or without an ARM compiler of GCC 14 or newer, the check prints VHAL_SKIP and passes.

vhal_check(CheckNordicHeaders.cmake)
