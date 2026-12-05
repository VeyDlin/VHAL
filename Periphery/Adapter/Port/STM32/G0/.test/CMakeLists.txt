# Host tests of the STM32 G0 timer adapter, built with optimisation and linked with the threads library. The shim holds the
# register model of the timers, and the shared USB host shim under Common supplies the System functions.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread)
