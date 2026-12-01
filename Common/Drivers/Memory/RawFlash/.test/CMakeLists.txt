# Host tests of the raw flash contract: the geometry and the shared address and range check. The header check compiles the
# contract header alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/RawFlash/IRawFlash.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)
