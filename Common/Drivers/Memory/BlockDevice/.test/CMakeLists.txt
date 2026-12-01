# Host tests of the block adapter over a raw flash part: the write-back buffer for a divisor of the 4 KB unit, the write-through
# path for a multiple, and the refusals of Attach. The adapter runs over the SPI NOR driver and its chip model (NOR folder).
# The header check compiles the adapter header alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Memory/NOR/.test"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/BlockDevice/RawFlashBlockDevice.h"
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/BlockDevice/RawFlash.md)
