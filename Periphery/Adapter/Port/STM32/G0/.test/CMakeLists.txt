# Host tests of the STM32 G0 adapters, built with optimisation and linked with the threads library. The shim replaces the umbrella
# header VHAL.h and the peripheral headers, which the G0 DMA adapter reaches too. The clock and the System functions come from the
# F4 host shim, which is on the include path after this folder's shim.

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
