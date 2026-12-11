# Host tests of volume detection: the MBR and GPT partition tables of in-memory disk images, the partition block device, and
# the file system probe. The FAT formatter is tested by mounting what it writes, on sparse and memory devices. The header checks compile each public header alone, the refusal snippets check the compile-time
# messages, and the size measurement shows what a build pays for the schemes and probes it lists. The wiki snippets of the
# folder are compiled as translation units.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Contract/FileSystemTypes.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Contract/IFileSystem.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Contract/Volume.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Partition/PartitionTable.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Partition/PartitionBlockDevice.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Partition/MbrPartitionScheme.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Partition/GptPartitionScheme.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Partition/PartitionDetector.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Volume/VolumeType.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Volume/FatBootSectorProbe.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Volume/ExFatBootSectorProbe.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Volume/VolumeProbe.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Fat/FatInternal.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Fat/FatFileSystem.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/Fat/FatFormat.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/ExFat/ExFatInternal.h"
  "${VHAL_ROOT}/Common/Utilities/FileSystem/ExFat/ExFatFileSystem.h"
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS
    -Wconversion)

vhal_fail(PartitionErrors INCLUDES "${VHAL_ROOT}/Common")

vhal_fail(VolumeErrors INCLUDES "${VHAL_ROOT}/Common")

vhal_fail(ContractErrors INCLUDES "${VHAL_ROOT}/Common")

vhal_fail(FatErrors INCLUDES "${VHAL_ROOT}/Common")

vhal_size(size/Size.cmake)

vhal_check(../../../Drivers/Memory/NOR/.test/CheckWikiSnippets.cmake ARGS Common/Utilities/FileSystem)
