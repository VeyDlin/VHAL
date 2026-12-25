# Host tests of the STM32 F4 adapters, built with optimisation and linked with the threads library. The shim replaces the umbrella
# header VHAL.h and the peripheral headers, and comes first, then Periphery, then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

vhal_size(size/SizeOtgFsF4.cmake)
