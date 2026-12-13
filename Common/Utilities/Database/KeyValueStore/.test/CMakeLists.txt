# Host tests of the key-value store over the power-cut model (PowerCutFlash.h). KeyValueStoreScenarios.h holds the single-record scenarios,
# which TestKeyValueStore.cpp runs on KeyValueStore. Every power-cut point of a sequence of writes and removes is swept, on both rewrite
# rules and write units 1, 8 and 16, with two or three erase units. TestKeyValueStore.cpp adds the group writes. The header check compiles
# the store alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Database/KeyValueStore/KeyValueStore.h"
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

# The page of the store is compiled by the NOR folder's snippet check, which takes any folder of .wiki.
vhal_check(../../../../Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Utilities/Database/KeyValueStore)
