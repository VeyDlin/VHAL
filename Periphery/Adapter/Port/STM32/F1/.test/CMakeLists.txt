# Host tests of the STM32 F1 adapters, built with optimisation and linked with the threads library. The shim replaces the umbrella
# header VHAL.h and the peripheral headers, and comes first, then Periphery, then Common. The GPIO scenarios are shared with the
# other STM32 ports, so the adapter test folder is on the include path for GpioExtiScenarios.h. The USART scenarios and the USART
# register model are shared with the F4 port, from the Common folder of the STM32 adapters. The USB tests use the shared rules and
# the scripted host of the USB device stack (Common/Protocols/Usb/.test), with the F1 register model in shim/.
vhal_test(
  GLOB Test*.cpp EXCEPT TestI2cAdapterF1.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery/Adapter/.test"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test"
    "${VHAL_ROOT}/Common/Protocols/Usb/.test"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread)

# The I2C test starts a thread that stands in for the interrupt.
vhal_test(
  TestI2cAdapterF1.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery/Adapter/.test"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test"
    "${VHAL_ROOT}/Common/Protocols/Usb/.test"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

vhal_size(size/SizeGpioUartF1.cmake)
vhal_size(size/SizeDmaPowerRtcF1.cmake)
vhal_size(size/SizeTimF1.cmake)
vhal_size(size/SizeAdcF1.cmake)
vhal_size(size/SizeCanF1.cmake)
vhal_size(size/SizeDacF1.cmake)
vhal_size(size/SizeI2sF1.cmake)
vhal_size(size/SizeUsbF1.cmake)

vhal_size(size/SizeFlashF1.cmake)
