# Measures what the ring store costs on a Cortex-M4 and a Cortex-M0+, at -Os, in bytes of text and RAM. Each row is its probe minus the
# baseline (BaselineStore.cpp), which drives the same flash with no store. The probes keep the store in a static object, so the RAM is the
# object's own. The probes are the store without statistics and the store with them, so the second row minus the first is what the statistics
# cost. The text limits are the measured costs of this build, which is deterministic: a row over its limit fails the script. The table
# helper checks the text only. The script prints VHAL_SKIP and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(ringStoreArmVersion)
if(ringStoreArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the RingStore size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${vhalSizeDir}"
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")

set(ringStoreLimit_ConfigStore_cortex-m4 3988)
set(ringStoreLimit_ConfigStore_cortex-m0plus 4540)
set(ringStoreLimit_ConfigStoreStatistics_cortex-m4 4460)
set(ringStoreLimit_ConfigStoreStatistics_cortex-m0plus 5112)

vhalSizeTable(
  RingStore
  "The ring store: the cost over the baseline, in bytes, at -Os"
  "cortex-m4;cortex-m0plus"
  "BaselineStore;ConfigStore;ConfigStoreStatistics"
  "ConfigStore|BaselineStore|Store, no statistics;ConfigStoreStatistics|BaselineStore|Store with statistics"
  ringStoreLimit)
