# Host tests of the Memory module. Each Test*.cpp file is one executable, built with the Common and Periphery include roots.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Memory/HeapManager.h"
  "${VHAL_ROOT}/Common/Utilities/Memory/HeapManagerCheck.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -Wconversion)

vhal_size(size/Size.cmake)

vhal_check(CheckWikiSnippets.cmake)
