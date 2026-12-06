# Host tests of the flash log over the power-cut model (PowerCutFlash.h): every power-cut point of a sequence of writes and removes, on
# both rewrite rules, write units 1, 8 and 16, and two or three erase units, plus the recovery of damaged records, the refusals of the
# configuration, the reserved keys, the payload bounds and the filled log. The header check compiles the log alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/FlashLog/FlashLog.h"
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_fail(
  RefusedGroups
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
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
