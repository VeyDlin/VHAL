# Host tests of the block adapter over a raw flash part: the write-back buffer for a divisor of the 4 KB unit, the write-through
# path for a multiple, and the refusals of Attach. The adapter runs over the SPI NOR driver and its chip model (NOR folder).
# Host tests of the block devices over memory: MemoryBlockDevice over a span, and RandomAccessBlockDevice over a random-access
# memory, with the range, write-protection, presence and device-error rules.
# Host tests of the random-access view of a block device: the whole-block and partial-block paths over a RAM disk, the range and
# the device errors. Host tests of the read-ahead wrapper: the window hits, the writes that drop it, the failed prefetch, and the
# clipped last range. The header checks compile each header alone.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Memory/NOR/.test"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Drivers/Memory/BlockDevice/RawFlashBlockDevice.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/BlockDevice/BlockDeviceMemory.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/BlockDevice/PrefetchBlockDevice.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/BlockDevice/MemoryBlockDevice.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/BlockDevice/RandomAccessBlockDevice.h"
  "${VHAL_ROOT}/Common/Drivers/Memory/BlockDevice/RamBlockDevice.h"
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/BlockDevice/RawFlash.md)

vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/BlockDevice/BlockDeviceMemory.md)

vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/BlockDevice/PrefetchBlockDevice.md)

vhal_check(../../NOR/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Memory/BlockDevice/MemoryBlockDevice.md)
