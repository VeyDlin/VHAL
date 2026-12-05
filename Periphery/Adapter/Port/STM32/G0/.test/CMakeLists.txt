# Host tests of the STM32 G0 timer adapter, built with optimisation and linked with the threads library. The shim holds the
# register model of the timers, and the shared USB host shim under Common supplies the System functions.

vhal_test(
  GLOB TestTim*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread)

# The FLASH adapter on its register model (shim/Stm32G0FlashSim.h). The model's own header comes first in the shim folder.
vhal_test(
  GLOB TestFlash*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -O2
    -pthread
  LIBS
    -pthread)
