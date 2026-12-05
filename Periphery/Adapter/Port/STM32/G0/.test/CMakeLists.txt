# Host tests of the STM32 G0 adapters, built with optimisation and linked with the threads library. The G0 I2C runs on the G4 register
# model (the same I2C v2 peripheral), so the G4 shim comes after the G0 shim, and the F4 shim after it for the tick (SimTick.h).

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/G4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread)
