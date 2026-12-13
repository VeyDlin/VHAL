# Host tests of the flash group log over the power-cut model (PowerCutFlash.h). FlashLogScenarios.h holds the single-record scenarios,
# which TestFlashGroupLog.cpp runs on FlashGroupLog. Every power-cut point of a sequence of writes and removes is swept, on both rewrite
# rules and write units 1, 8 and 16, with two or three erase units. TestFlashGroupLog.cpp adds the group writes. The header check compiles
# the log alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/FlashLog/FlashGroupLog.h"
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_fail(
  RefusedPayload
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_size(size/Size.cmake)

# The page of the log is compiled by the NOR folder's snippet check, which takes any folder of .wiki.
vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/FlashLog)
