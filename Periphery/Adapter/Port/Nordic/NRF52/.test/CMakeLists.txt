# Host tests of the nRF52 port's pure rules: the TIMER and RTC prescalers, the tick conversions, the 24-bit RTC counter and the software
# calendar of the RTC (ClockMathNRF52.h, RtcCalendarNRF52.h), the SAADC conversion (Helper/SaadcConversion.h), and the NVMC region and
# sector map (Helper/NvmcRegion.h). The adapters themselves need the MDK of the chip, so they are built for the target only (the NRF52840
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
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)
