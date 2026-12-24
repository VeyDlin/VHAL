# Host tests of the Memory module. Each Test*.cpp file is one executable, built with the Common and Periphery include roots.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery")

# The ring buffer test takes the ring buffer shim of the Buffer module, which replaces VHAL.h and defines the System functions it reaches.
vhal_test(
  ManagedHeapRing.cpp
  INCLUDES
    "${VHAL_ROOT}/Common/Utilities/Buffer/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(
  fail
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Memory/HeapManager.h"
  "${VHAL_ROOT}/Common/Utilities/Memory/HeapManagerCheck.h"
  "${VHAL_ROOT}/Common/Utilities/Memory/HeapPolicies.h"
  "${VHAL_ROOT}/Common/Utilities/Memory/ManagedHeap.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -Wconversion)

vhal_size(size/Size.cmake)

vhal_check(CheckWikiSnippets.cmake)
