# Host tests of the BQ27441 driver against a simulated gauge. The shim replaces the umbrella header VHAL.h and comes first, then
# Periphery (for the System declaration), then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_declared(Test*.cpp TestBQ27441Layout.cpp)
