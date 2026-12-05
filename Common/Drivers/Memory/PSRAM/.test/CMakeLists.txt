# Host tests of the serial PSRAM driver and its chip model (SimSpiPsram.h). The chip model is checked first, rule by rule; the
# driver's tests run over it. The header check compiles each header of the folder alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Memory/RandomAccess/.test"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/PSRAM/SpiPsram.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/PSRAM/SpiPsramChip.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/PSRAM/IC/APS6404L.h"
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_size(size/Size.cmake)

vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/PSRAM)
