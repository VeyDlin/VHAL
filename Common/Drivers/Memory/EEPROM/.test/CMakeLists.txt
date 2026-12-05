# Host tests of the EEPROM driver. The shim replaces the umbrella header VHAL.h and comes first, then Periphery, then Common.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Memory/RandomAccess/.test")

vhal_size(size/Size.cmake)

# The page of the driver is compiled by the NOR folder's snippet check, which takes any folder of .wiki.
vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/EEPROM)
