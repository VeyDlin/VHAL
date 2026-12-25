# Host tests of the STM32 G0 ADC and timer adapters, built with optimisation and linked with the threads library. Each test file
# has its own shim in this folder. The F4 host shim supplies the clock and the System functions the ADC tests use, and it sits on
# the include path after this folder's shim.

vhal_test(
  GLOB TestAdc*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

vhal_test(
  GLOB TestTim*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 IWDG adapter. The G0 IWDG is the same v1 peripheral as F1 and F4, with its own register model in shim.

vhal_test(
  GLOB TestIwdg*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# The power adapter on its register model (shim/Stm32G0PwrSim.h). The model's own header comes first in the shim folder.
vhal_test(
  GLOB TestPower*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# The FLASH adapter on its register model (shim/Stm32G0FlashSim.h). The model's own header comes first in the shim folder.
vhal_test(
  GLOB TestFlash*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 I2C adapter, built with optimisation and linked with the threads library. The register model, the
# timing spec and the umbrella stand-in are this folder's own copies in shim, and the F4 shim supplies the tick (SimTick.h).

vhal_test(
  GLOB TestI2C*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 DMA channel adapter. The register model of DMA1 and its DMAMUX requests is shim/Stm32G0DmaSim.h.
vhal_test(
  GLOB TestDma*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 FDCAN adapter. The register model of FDCAN1 and its message RAM is shim/Stm32G0FdcanSim.h.
vhal_test(
  GLOB TestCan*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 DAC adapter. The register model of DAC1 is shim/Stm32G0DacSim.h, and the DMA model comes with it.
vhal_test(
  GLOB TestDac*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 comparator adapter. The register model of COMP1 and COMP2 and of their EXTI lines is shim/Stm32G0CompSim.h.
vhal_test(
  GLOB TestComp*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 RNG adapter. The register model of the RNG and of its AHB1 clock and reset bits is shim/Stm32G0RngSim.h.
vhal_test(
  GLOB TestRng*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 RTC adapter. The register model of the calendar, the alarms, the wakeup timer and the TAMP backup registers is
# shim/Stm32G0RtcSim.h.
vhal_test(
  GLOB TestRtc*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 USART adapter. The register model of the two USART instances is shim/Stm32G0UsartSim.h.
vhal_test(
  GLOB TestUart*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 SPI adapter. The register model of SPI1 and SPI2 is shim/Stm32G0SpiSim.h.
vhal_test(
  GLOB TestSpi*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 I2S adapter. The I2S block is the SPI register model with the I2S names (shim/Stm32G0I2sSim.h).
vhal_test(
  GLOB TestI2S*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)

# Host tests of the STM32 G0 GPIO adapter. The register model of GPIOA and GPIOB and of the EXTI lines is shim/Stm32G0GpioSim.h.
vhal_test(
  GLOB TestGpio*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread
  THREADS)
