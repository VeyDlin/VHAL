# Host tests of the SPI NOR driver and its chip model (SimSpiNor.h). The chip model is checked first, rule by rule, against the
# design's section 8.1; the driver's tests run over it. The header check compiles each header of the folder alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/NOR/SpiNor.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/NOR/SpiNorChip.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/NOR/SpiNorSfdp.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/NOR/SpiNorBlockView.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/NOR/IC/W25Q16JV.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/NOR/IC/W25Q64JV.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/NOR/IC/W25Q128JV.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/NOR/IC/W25M512JW.h"
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_size(size/Size.cmake)

vhal_check(CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/NOR)
