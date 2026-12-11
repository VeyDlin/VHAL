# Measures the bootloader image on a Cortex-M4 and a Cortex-M0+ at -Os, in bytes of text and RAM. Each probe is one program: a loop over a
# transport or a loader, with the stub flash of the shim. A row's cost is its probe minus its baseline, and the baseline is the loop over
# the same kind of link with nothing on it: SizeBaselinePacket for the packet link (the BLE rows) and SizeBaselineRaw for the raw link (the
# USB row). So the link's own code cancels, and a row is the protocol and the bootloader on that link.
#
# The rows are the two BLE-shape bootloader rows (FLASH and AES over CompactStreamingProtocol<20, 4>), the USB shape and the protocol
# alone. When the bootloader moves to VUB, the same probes give the after rows. The script prints a markdown table and the toolchain. It
# prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14. It fails when a program does not build.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(bootloaderArmVersion)
if(bootloaderArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the bootloader size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

# The shim of this folder comes first, so the umbrella header is the probe's stand-in and not the port's.
set(vhalSizeIncludes
  -I "${vhalSizeDir}/shim"
  -I "${vhalSizeDir}"
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")

set(bootloaderCpus cortex-m4 cortex-m0plus)
set(bootloaderProbes SizeBaselinePacket SizeBaselineRaw SizeBaselineVub SizeBaselineVubBle SizeCsp SizeFlashCsp SizeAesCsp SizeFlashRaw SizeFlashVubAll SizeFlashVubDefault SizeFlashVubBle)
set(bootloaderRows
  "SizeFlashCsp|SizeBaselinePacket|FLASHBootloader over CompactStreamingProtocol<20, 4> (BLE shape, baseline: packet link)"
  "SizeAesCsp|SizeBaselinePacket|AESFLASHBootloader<AES128, CTR> over CompactStreamingProtocol<20, 4> (baseline: packet link)"
  "SizeFlashVubBle|SizeBaselineVubBle|FLASHBootloader over VUB over BleLink, default options, sessionless (baseline: the VUB transport over BleLink)"
  "SizeFlashRaw|SizeBaselineRaw|FLASHBootloader over a raw link (USB shape, baseline: raw link)"
  "SizeCsp|SizeBaselinePacket|CompactStreamingProtocol<20, 4> alone on the packet link (baseline: packet link)"
  "SizeFlashVubDefault|SizeBaselineVub|FLASHBootloader over VUB, default options (baseline: the VUB transport)"
  "SizeFlashVubAll|SizeBaselineVub|FLASHBootloader over VUB, all commands (baseline: the VUB transport)"
  "SizeFlashVubDefault|SizeBaselineRaw|FLASHBootloader over VUB, default options, whole image (baseline: raw link)")

vhalSizeTable(
  "Bootloader"
  "The bootloader image at -Os, in bytes."
  "${bootloaderCpus}"
  "${bootloaderProbes}"
  "${bootloaderRows}"
  "bootloaderLimit")

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE armVersionOut
  ERROR_QUIET)
string(REPLACE "\r" "" armVersionOut "${armVersionOut}")
string(REGEX MATCH "^[^\n]*" armVersionLine "${armVersionOut}")
message("${armVersionLine}")
