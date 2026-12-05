# Host tests of the STM32 G0 adapters, the ADC and the timer, built with optimisation and linked with the threads library. Each
# test file has its own shim in this folder. The F4 host shim supplies the clock and the System functions the ADC tests use, and
# it sits on the include path after this folder's shim.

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
