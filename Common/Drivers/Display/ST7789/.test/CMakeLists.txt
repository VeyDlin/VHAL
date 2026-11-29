# Host tests of the ST7789 wire bytes against a simulated SPI bus and pins. The shim replaces the umbrella header VHAL.h and comes
# first, then Periphery (for the System declaration), then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_declared(Test*.cpp TestST7789Wire.cpp)
