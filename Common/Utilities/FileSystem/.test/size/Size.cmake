# Measures what volume detection costs on a Cortex-M4 and a Cortex-M0+, at -Os, in bytes. Each row is a probe program minus the
# baseline program, which reads the same medium and runs the same loop with no detection in it. The medium stores zero bytes in
# volatile storage, so the compiler cannot fold a scheme or a probe away: a build that names GPT or exFAT links its code, and a
# build that does not name it links none of it. The table prints text and RAM (data plus bss), and the script fails when a cost
# grows above its limit or a program does not build. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent
# or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
set(vhalSizeMain "${vhalSizeDir}/SizeMain.cpp")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the volume detection size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes -I "${VHAL_ROOT}/Common")

# The programs: the baseline, the partition scheme lists, the partition device, the boot-sector probes, and the three FAT and
# Volume rows.
set(fsProbes baseline mbr_table mbr_gpt_table partition_device fat_probe fat_exfat_probe fat_read fat_write volume_fat exfat_read volume_fat_exfat)

# The rows: the probe, its baseline, and the label the table prints.
set(fsRows
  "mbr_table|baseline|MBR partition table"
  "mbr_gpt_table|baseline|MBR and GPT partition tables"
  "partition_device|baseline|Partition block device"
  "fat_probe|baseline|FAT12/16/32 boot-sector probe"
  "fat_exfat_probe|baseline|FAT and exFAT boot-sector probes"
  "fat_read|baseline|FAT read-only build"
  "fat_write|baseline|FAT read-write build"
  "volume_fat|baseline|Volume over one FAT module"
  "exfat_read|baseline|exFAT read-only module"
  "volume_fat_exfat|baseline|Volume over FAT and exFAT modules")

set(fsCpus cortex-m4 cortex-m0plus)

# The text limits in bytes of cost. They are the measured costs of this build, which is deterministic; a row over its limit fails
# the script. Every row's RAM is the baseline's, so the table prints 0.
set(fsLimit_mbr_table_cortex-m4 300)
set(fsLimit_mbr_table_cortex-m0plus 344)
set(fsLimit_mbr_gpt_table_cortex-m4 2372)
set(fsLimit_mbr_gpt_table_cortex-m0plus 3192)
set(fsLimit_partition_device_cortex-m4 304)
set(fsLimit_partition_device_cortex-m0plus 604)
set(fsLimit_fat_probe_cortex-m4 556)
set(fsLimit_fat_probe_cortex-m0plus 804)
set(fsLimit_fat_exfat_probe_cortex-m4 776)
set(fsLimit_fat_exfat_probe_cortex-m0plus 1132)
set(fsLimit_fat_read_cortex-m4 6388)
set(fsLimit_fat_read_cortex-m0plus 6848)
set(fsLimit_fat_write_cortex-m4 13494)
set(fsLimit_fat_write_cortex-m0plus 14622)
set(fsLimit_volume_fat_cortex-m4 13634)
set(fsLimit_volume_fat_cortex-m0plus 14798)
# #164: the decoder rejects overlong forms, surrogates and code points above U+10FFFF. exfat_read grew from 7468 to 7480 bytes on
# Cortex-M4 and from 8016 to 8040 on Cortex-M0+. A Utf8::IsValid pass tried first measured 7592 and 8136, and was dropped.
set(fsLimit_exfat_read_cortex-m4 7480)
set(fsLimit_exfat_read_cortex-m0plus 8040)
# #164: the same change. volume_fat_exfat grew from 20298 to 20326 on Cortex-M4 and from 21862 to 21910 on Cortex-M0+. The
# IsValid pass measured 20438 and 22010, and was dropped.
set(fsLimit_volume_fat_exfat_cortex-m4 20326)
set(fsLimit_volume_fat_exfat_cortex-m0plus 21910)

vhalSizeTable(FileSystem "### Volume detection, cost against the baseline, -Os" "${fsCpus}" "${fsProbes}" "${fsRows}" fsLimit)
