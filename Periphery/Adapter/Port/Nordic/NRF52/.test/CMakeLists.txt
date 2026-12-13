# Host tests of the nRF52840 port's pure arithmetic: the TIMER and RTC prescalers, the tick conversions, the 24-bit RTC counter and the
# software calendar of the RTC. The adapters themselves need the MDK, so they are built for the target only (the NRF52840 demo folder).
# The helper headers have no register access and are compiled alone, with the warnings of the device flags.

vhal_test(GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/ClockMathNRF52.h"
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/RtcCalendarNRF52.h"
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)
