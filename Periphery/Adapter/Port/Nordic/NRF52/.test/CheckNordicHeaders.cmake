# Checks that each nRF52 UART and I2C adapter header compiles alone with the ARM compiler, against the nRF52840 MDK and the CMSIS core of the
# port's Drivers submodules: -std=gnu++23 -Wall -Wextra -Wconversion -Werror, with the device macros of the nRF52840 demo. The inputs are
# VHAL_ARM_CXX (the ARM compiler), VHAL_ROOT (the repository root) and VHAL_WORK_DIR (a folder for the probes). The script prints VHAL_SKIP
# and passes when the compiler is missing or older than GCC 14, or when the MDK or the CMSIS core is not checked out.
cmake_minimum_required(VERSION 3.25)

set(port "${VHAL_ROOT}/Periphery/Adapter/Port/Nordic/NRF52")
set(mdkDir "${port}/Drivers/nrfx/bsp/stable/mdk")
set(chipDir "${mdkDir}/nrf52/nrf52840")
set(coreInclude "${port}/Drivers/CMSIS/Core/CMSIS/Core/Include")

if(NOT EXISTS "${mdkDir}/nrf.h" OR NOT EXISTS "${coreInclude}/core_cm4.h")
  message("VHAL_SKIP: the nRF52 MDK or the CMSIS core is not checked out: the nRF52 adapter headers were not compiled")
  return()
endif()

execute_process(
  COMMAND "${VHAL_ARM_CXX}" -dumpfullversion
  RESULT_VARIABLE versionResult
  OUTPUT_VARIABLE versionOut
  ERROR_QUIET)

if(NOT versionResult EQUAL 0)
  message("VHAL_SKIP: the ARM compiler ${VHAL_ARM_CXX} is not on the PATH: the nRF52 adapter headers were not compiled")
  return()
endif()

string(REGEX MATCH "^[0-9]+" armMajor "${versionOut}")
if(armMajor LESS 14)
  message("VHAL_SKIP: the ARM compiler is GCC ${versionOut}, older than GCC 14: the nRF52 adapter headers were not compiled")
  return()
endif()

set(headers UartAdapterNRF52.h I2cAdapterNRF52.h)
foreach(header IN LISTS headers)
  get_filename_component(stem "${header}" NAME_WE)
  set(probe "${VHAL_WORK_DIR}/Probe${stem}.cpp")
  file(WRITE "${probe}" "#include <Adapter/Port/Nordic/NRF52/${header}>\n")

  execute_process(
    COMMAND "${VHAL_ARM_CXX}"
      -std=gnu++23 -fsyntax-only -Wall -Wextra -Wconversion -Werror
      -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
      -DVHAL_NORDIC -DVHAL_NORDIC_NRF52 -DNRF52840_XXAA
      -I "${mdkDir}" -I "${chipDir}" -I "${coreInclude}"
      -I "${VHAL_ROOT}/Periphery" -I "${VHAL_ROOT}/Common"
      "${probe}"
    RESULT_VARIABLE compileResult
    OUTPUT_VARIABLE compileOut
    ERROR_VARIABLE compileErr)

  if(NOT compileResult EQUAL 0)
    message("${compileOut}${compileErr}")
    message(FATAL_ERROR "NRF52 HEADER DOES NOT COMPILE ALONE: ${header}")
  endif()

  message("nRF52 header compiles alone with the ARM compiler: ${header}")
endforeach()
