# Host tests of the SWD debug port. The shim replaces the umbrella header VHAL.h and comes first, then Periphery (for the System
# declaration), then Common, then the SWD folder itself.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "..")
