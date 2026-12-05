# Host tests of the STM32 G4 adapters, built with optimisation and linked with the threads library. The shim replaces the umbrella
# header VHAL.h and the peripheral headers, and comes first. The F4 shim comes after it for the tick (SimTick.h) it shares.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread)

vhal_size(size/SizeG4I2c.cmake)
