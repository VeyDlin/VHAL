# The F4 OTG FS adapter as one translation unit for the Cortex-M4 of the F411, with the real CMSIS headers of the part (-DSTM32F411xE).
# The object is compiled at -Os with the float flags of the Cortex-M4, and the size tool prints its text and its data and bss, which
# is the RAM the adapter object takes. The script prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than
# GCC 14, or the size tool is absent. The inputs are VHAL_ARM_CXX, VHAL_ARM_SIZE, VHAL_ROOT and VHAL_WORK_DIR.
cmake_minimum_required(VERSION 3.25)

include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(otgArmVersion)
if(otgArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the F4 OTG FS adapter was not measured")
  return()
endif()

execute_process(
  COMMAND "${VHAL_ARM_SIZE}" --version
  RESULT_VARIABLE sizeProbe
  OUTPUT_QUIET
  ERROR_QUIET)
if(NOT sizeProbe EQUAL 0)
  message("VHAL_SKIP: ${VHAL_ARM_SIZE} is absent: the F4 OTG FS adapter was not measured")
  return()
endif()

file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

vhalSizeFloatFlags(otgFloatFlags cortex-m4)
set(otgF4Folder "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F4")
set(otgObject "${VHAL_WORK_DIR}/SizeOtgFsF4.o")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" -std=c++23 -mcpu=cortex-m4 -mthumb ${otgFloatFlags} -Os -fno-exceptions -fno-rtti
    -ffunction-sections -fdata-sections -Wall -Wextra -Werror -DSTM32F411xE
    -I "${otgF4Folder}/Drivers/CMSIS/Core/Include"
    -I "${otgF4Folder}/Drivers/CMSIS/Device/Include"
    -I "${VHAL_ROOT}/Periphery"
    -I "${VHAL_ROOT}/Common"
    -c "${CMAKE_CURRENT_LIST_DIR}/SizeOtgFsF4.cpp"
    -o "${otgObject}"
  RESULT_VARIABLE objResult
  ERROR_VARIABLE objError
  OUTPUT_QUIET)
if(NOT objResult EQUAL 0)
  message(FATAL_ERROR "SIZE OBJECT FAILED: the F4 OTG FS adapter did not build for the F411: ${objError}")
endif()

execute_process(
  COMMAND "${VHAL_ARM_SIZE}" "${otgObject}"
  RESULT_VARIABLE sizeResult
  OUTPUT_VARIABLE sizeOut
  ERROR_QUIET)
if(NOT sizeResult EQUAL 0)
  message(FATAL_ERROR "SIZE FAILED: ${VHAL_ARM_SIZE}")
endif()
message("F4 OTG FS adapter, -Os for the Cortex-M4 of the F411 (text, data, bss of the adapter object):\n${sizeOut}")
