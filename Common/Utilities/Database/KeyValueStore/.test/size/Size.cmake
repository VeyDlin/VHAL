# Measures what the key-value store costs over the MCU flash on a Cortex-M0+ and a Cortex-M4 at -Os, in bytes of text and RAM. The internal
# flash alone is the first row, over the same region, so the second row shows the cost of the store on top of the flash: its probe
# minus the internal-flash probe of the same CPU. Each row's probe minus its baseline is the cost of the probe itself.
#
# The script prints a markdown table and the toolchain. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or
# older than GCC 14. It fails when a program does not build. The adapter is a stub, so the probes need no vendor HAL.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(keyValueStoreArmVersion)
if(keyValueStoreArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the key-value store size table was not measured")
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

set(keyValueStoreCpus cortex-m4 cortex-m0plus)
set(keyValueStoreProbes SizeBaseline SizeInternal SizeKeyValueStore SizeKeyValueStoreKey8 SizeKeyValueStoreKey32)
set(keyValueStoreRows
  "SizeInternal|SizeBaseline|InternalFlash alone, over a 64 KB region"
  "SizeKeyValueStore|SizeInternal|KeyValueStore<32> with WriteGroup over InternalFlash, on top of the flash"
  "SizeKeyValueStoreKey8|SizeInternal|KeyValueStore<32, uint8> with WriteGroup over InternalFlash, on top of the flash"
  "SizeKeyValueStoreKey32|SizeInternal|KeyValueStore<32, uint32> with WriteGroup over InternalFlash, on top of the flash")

vhalSizeTable(
  "KeyValueStore"
  "The cost of the key-value store over the MCU flash at -Os, in bytes."
  "${keyValueStoreCpus}"
  "${keyValueStoreProbes}"
  "${keyValueStoreRows}"
  "keyValueStoreLimit")

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE armVersionOut
  ERROR_QUIET)
string(REPLACE "\r" "" armVersionOut "${armVersionOut}")
string(REGEX MATCH "^[^\n]*" armVersionLine "${armVersionOut}")
message("${armVersionLine}")
