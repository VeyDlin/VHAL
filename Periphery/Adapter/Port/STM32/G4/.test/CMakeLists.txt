# Host tests of the STM32 G4 FLASH adapter on the register model of shim/Stm32G4FlashSim.h: the page geometry, the start and
# wait of an erase, the refusals, the busy flag and the ECC NMI hook. The shim replaces the device header, and comes first, then
# Periphery, then Common.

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
