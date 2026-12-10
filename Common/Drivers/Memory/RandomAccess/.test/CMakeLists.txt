# Host tests of the memory contracts, the bump allocator and Record<T>: the shared read range check, the addresses the allocator
# hands out, and the typed record over a memory. The header check compiles each header alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/RandomAccess/IRandomAccessMemory.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/RandomAccess/BumpAllocator.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/RandomAccess/Record.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/RandomAccess/MappedMemory.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_fail(
  RefusedRecord
  INCLUDES
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

# The page of the contracts is compiled by the NOR folder's snippet check, which takes any folder of .wiki.
vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/RandomAccess)
