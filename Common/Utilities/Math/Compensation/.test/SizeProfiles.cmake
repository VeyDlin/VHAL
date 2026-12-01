# Measures what the compensation blocks cost, in bytes, on a Cortex-M4 with the single-precision FPU (hard float ABI), on a Cortex-M4
# with soft float (the same part with its FPU not used), and on a Cortex-M0+ (no FPU). Each .cpp of size/ is one configuration: its name
# gives the target and the float ABI (m4_ hard, m4s_ soft, m0_ soft). Each probe is linked with SizeMain.cpp, and a row is the linked image
# of the probe minus the image of the same entry linked with SizeBaseline.cpp under the same flags, so the table gives the cost of the
# block and the shared library code it reaches, and not of the entry. Text is the flash cost, and RAM is the data plus bss of the image.
# The script fails when a probe does not build. It prints the VHAL_SKIP marker and returns when the ARM compiler is absent or older than
# GCC 14.
cmake_minimum_required(VERSION 3.25)

set(sizeDir "${CMAKE_CURRENT_LIST_DIR}/size")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(armVersion)
if(armVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the compensation probe sizes were not run")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(commonFlags -std=gnu++23 -mthumb -fno-rtti -fno-exceptions -Os -ffunction-sections -fdata-sections -Wall -Wextra -Werror)
set(m4HardFlags ${commonFlags} -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard)
set(m4SoftFlags ${commonFlags} -mcpu=cortex-m4 -mfloat-abi=soft)
set(m0Flags ${commonFlags} -mcpu=cortex-m0plus -mfloat-abi=soft)
set(probeIncludes -I "${sizeDir}/shim" -I "${VHAL_ROOT}/Periphery" -I "${VHAL_ROOT}/Common")
set(entryMain "${CMAKE_CURRENT_LIST_DIR}/SizeMain.cpp")
set(entryBaseline "${CMAKE_CURRENT_LIST_DIR}/SizeBaseline.cpp")

vhalSizeLinkedTable("${entryMain}" "${entryBaseline}" "${sizeDir}" "${probeIncludes}" "${m4HardFlags}" "${m4SoftFlags}" "${m0Flags}")
