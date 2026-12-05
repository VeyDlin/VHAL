# The G4 I2C v2 adapter as one translation unit for the Cortex-M4 of the G431, with the real CMSIS and LL headers of the part
# (-DSTM32G431xx). The object is compiled at -Os with the float flags of the Cortex-M4, and the size tool prints its text and its
# data and bss. The script prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14, or the size
# tool is absent. The inputs are VHAL_ARM_CXX, VHAL_ARM_SIZE, VHAL_ROOT and VHAL_WORK_DIR.
cmake_minimum_required(VERSION 3.25)

include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(i2cArmVersion)
if(i2cArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the G4 I2C adapter was not measured")
  return()
endif()

execute_process(
  COMMAND "${VHAL_ARM_SIZE}" --version
  RESULT_VARIABLE sizeProbe
  OUTPUT_QUIET
  ERROR_QUIET)
if(NOT sizeProbe EQUAL 0)
  message("VHAL_SKIP: ${VHAL_ARM_SIZE} is absent: the G4 I2C adapter was not measured")
  return()
endif()

file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

vhalSizeFloatFlags(i2cFloatFlags cortex-m4)
set(i2cG4Folder "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/G4")
set(i2cObject "${VHAL_WORK_DIR}/SizeG4I2c.o")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" -std=c++23 -mcpu=cortex-m4 -mthumb ${i2cFloatFlags} -Os -fno-exceptions -fno-rtti
    -ffunction-sections -fdata-sections -Wall -Wextra -Werror -DSTM32G431xx -DUSE_FULL_LL_DRIVER
    -I "${i2cG4Folder}/Drivers/CMSIS/Core/Include"
    -I "${i2cG4Folder}/Drivers/CMSIS/Device/Include"
    -I "${i2cG4Folder}/Drivers/HAL/Inc"
    -I "${VHAL_ROOT}/Periphery"
    -I "${VHAL_ROOT}/Common"
    -c "${CMAKE_CURRENT_LIST_DIR}/SizeG4I2c.cpp"
    -o "${i2cObject}"
  RESULT_VARIABLE objResult
  ERROR_VARIABLE objError
  OUTPUT_QUIET)
if(NOT objResult EQUAL 0)
  message(FATAL_ERROR "SIZE OBJECT FAILED: the G4 I2C adapter did not build for the G431: ${objError}")
endif()

execute_process(
  COMMAND "${VHAL_ARM_SIZE}" "${i2cObject}"
  RESULT_VARIABLE sizeResult
  OUTPUT_VARIABLE sizeOut
  ERROR_QUIET)
if(NOT sizeResult EQUAL 0)
  message(FATAL_ERROR "SIZE FAILED: ${VHAL_ARM_SIZE}")
endif()
message("G4 I2C adapter, -Os for the Cortex-M4 of the G431 (text, data, bss of the adapter object):\n${sizeOut}")
