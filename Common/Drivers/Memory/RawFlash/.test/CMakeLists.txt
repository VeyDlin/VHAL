# Host tests of the raw flash contract: the geometry and the shared address and range check, and InternalFlash on a fake port
# adapter (the region checks, the write unit, the once rule, the bounded erase wait and the NMI forward). The header check compiles
# the contract header and InternalFlash.h alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/RawFlash/IRawFlash.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/RawFlash/InternalFlash.h"
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

# The page of the raw contract is compiled by the NOR folder's snippet check, which takes any folder of .wiki.
vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/RawFlash)
