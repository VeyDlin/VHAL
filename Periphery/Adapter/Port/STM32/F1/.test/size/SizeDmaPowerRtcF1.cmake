# The F1 DMA, power and RTC adapters as one translation unit for the Cortex-M3 of the F103, with the real CMSIS headers of the part
# (-DSTM32F103xB -DUSE_FULL_LL_DRIVER -Wno-register). The object is compiled at -Os, and the size tool prints its text and its data and bss, which is the RAM the
# adapters take. The script prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14, or the
# size tool is absent. The inputs are VHAL_ARM_CXX, VHAL_ARM_SIZE, VHAL_ROOT and VHAL_WORK_DIR.
cmake_minimum_required(VERSION 3.25)

include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(f1ArmVersion)
if(f1ArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the F1 DMA, power and RTC adapters were not measured")
  return()
endif()

execute_process(
  COMMAND "${VHAL_ARM_SIZE}" --version
  RESULT_VARIABLE sizeProbe
  OUTPUT_QUIET
  ERROR_QUIET)
if(NOT sizeProbe EQUAL 0)
  message("VHAL_SKIP: ${VHAL_ARM_SIZE} is absent: the F1 DMA, power and RTC adapters were not measured")
  return()
endif()

file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

vhalSizeFloatFlags(f1FloatFlags cortex-m3)
set(f1Folder "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/F1")
set(f1Object "${VHAL_WORK_DIR}/SizeDmaPowerRtcF1.o")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" -std=c++23 -mcpu=cortex-m3 -mthumb ${f1FloatFlags} -Os -fno-exceptions -fno-rtti
    -ffunction-sections -fdata-sections -Wall -Wextra -Werror -DSTM32F103xB -DUSE_FULL_LL_DRIVER -Wno-register
    -I "${CMAKE_CURRENT_LIST_DIR}/config-dma-power-rtc"
    -isystem "${f1Folder}/Drivers/CMSIS/Core/Include"
    -isystem "${f1Folder}/Drivers/CMSIS/Device/Include"
    -isystem "${f1Folder}/Drivers/HAL/Inc"
    -I "${VHAL_ROOT}/Periphery"
    -I "${VHAL_ROOT}/Common"
    -c "${CMAKE_CURRENT_LIST_DIR}/SizeDmaPowerRtcF1.cpp"
    -o "${f1Object}"
  RESULT_VARIABLE objResult
  ERROR_VARIABLE objError
  OUTPUT_QUIET)
if(NOT objResult EQUAL 0)
  message(FATAL_ERROR "SIZE OBJECT FAILED: the F1 DMA, power and RTC adapters did not build for the F103: ${objError}")
endif()

execute_process(
  COMMAND "${VHAL_ARM_SIZE}" "${f1Object}"
  RESULT_VARIABLE sizeResult
  OUTPUT_VARIABLE sizeOut
  ERROR_QUIET)
if(NOT sizeResult EQUAL 0)
  message(FATAL_ERROR "SIZE FAILED: ${VHAL_ARM_SIZE}")
endif()
message("F1 DMA, power and RTC adapters, -Os for the Cortex-M3 of the F103 (text, data, bss of the objects):\n${sizeOut}")
