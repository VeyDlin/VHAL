# Measures what FlashEeprom costs over the key-value store over the MCU flash on a Cortex-M0+ and a Cortex-M4 at -Os, in bytes of text and RAM.
# The internal flash alone is the base. The store row is the store's probe minus that base, and the two emulation rows are each probe minus
# the store probe, so each shows the cost of the emulation on top of the store: scan keeps no RAM, mirror keeps Capacity bytes.
#
# The script prints a markdown table and the toolchain. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or
# older than GCC 14. It fails when a program does not build. The adapter is a stub, so the probes need no vendor HAL.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(flashEepromArmVersion)
if(flashEepromArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the FlashEeprom size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

# The shim of the key-value store probes comes first, so the umbrella header is the stand-in of that folder and not the port's.
set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common/Utilities/Database/KeyValueStore/.test/size/shim"
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")

set(flashEepromCpus cortex-m4 cortex-m0plus)
set(flashEepromProbes SizeInternal SizeFlashEepromStore SizeFlashEepromScan SizeFlashEepromMirror)
set(flashEepromRows
  "SizeFlashEepromStore|SizeInternal|KeyValueStore<8> over InternalFlash, on top of the flash"
  "SizeFlashEepromScan|SizeFlashEepromStore|FlashEeprom scan, on top of the store"
  "SizeFlashEepromMirror|SizeFlashEepromStore|FlashEeprom mirror, on top of the store")

vhalSizeTable(
  "FlashEeprom"
  "The cost of the flash EEPROM over the key-value store at -Os, in bytes."
  "${flashEepromCpus}"
  "${flashEepromProbes}"
  "${flashEepromRows}"
  "flashEepromLimit")

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE armVersionOut
  ERROR_QUIET)
string(REPLACE "\r" "" armVersionOut "${armVersionOut}")
string(REGEX MATCH "^[^\n]*" armVersionLine "${armVersionOut}")
message("${armVersionLine}")
