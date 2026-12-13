# Host tests of the EEPROM driver. The shim replaces the umbrella header VHAL.h and comes first, then Periphery, then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Memory/RandomAccess/.test"
    "${VHAL_ROOT}/Common/Utilities/Database/KeyValueStore/.test")

vhal_size(size/Size.cmake)

vhal_size(size/SizeFlashEeprom.cmake)

vhal_fail(
  RefusedFlashEeprom
  INCLUDES
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/Eeprom/FlashEeprom.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/Eeprom/SpiEeprom.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/Eeprom/SpiEepromChip.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/Eeprom/IC/Microchip25xx040A.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/Eeprom/IC/Microchip25xx256.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/Eeprom/IC/STM95M02.h"
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

# The page of the driver is compiled by the NOR folder's snippet check, which takes any folder of .wiki.
vhal_check(../../Nor/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/Eeprom)
