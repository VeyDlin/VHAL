# Host tests of the nRF52 adapters' pure rules: the SAADC conversion (Helper/SaadcConversion.h) and the NVMC region and sector map
# (Helper/NvmcRegion.h). The adapters themselves need the MDK of the chip and are built for the target only. The header check compiles
# both helpers alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/Helper/SaadcConversion.h"
  "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52/Helper/NvmcRegion.h"
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)
