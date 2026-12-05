# Host tests of the memory bus: the plain SPI bus over the SPI fake of the register bus (FakeSpi.h, in the RegisterBus test folder).
# The header check compiles each bus header alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Bus/RegisterBus/.test"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Bus/FlashBus/IFlashBus.h"
  "${VHAL_ROOT}/Common/Drivers/Bus/FlashBus/SpiFlashBus.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_check(../../../Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Bus/FlashBus)
