# Measures what the I2cEeprom driver and Record<T> cost on a Cortex-M0+ and a Cortex-M4, at -Os, in bytes of text and of RAM. Each
# cost is a program minus the baseline of the same CPU, which makes the same entry with no driver. The driver row is I2cEeprom
# alone; the record row adds the allocator and the typed wrapper over it. The stub row is the wrapper without the driver. The second
# table is the sizeof of the driver and the record, read from the compiler, so a change of the object layout shows as a number. The script prints the VHAL_SKIP marker and passes when the ARM compiler is absent or
# older than GCC 14. It fails when a program does not build.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(eepromArmVersion)
if(eepromArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the I2cEeprom size table was not measured")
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

set(eepromSizeCpus cortex-m0plus cortex-m4)
set(eepromSizeOptimisations Os)


# One row: the text and the RAM of a program minus the baseline of its CPU. Sets resultVar to "ok" when the row is printed, or to
# "failed" when a program does not build.
function(eepromSizeRow resultVar opt cpu baseline label name source)
  vhalSizeProgram(program "${opt}" "${cpu}" "${name}-${opt}-${cpu}" "${source}")
  if(program STREQUAL "failed")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  string(REPLACE " " ";" baselineParts "${baseline}")
  list(GET baselineParts 0 baselineText)
  list(GET baselineParts 1 baselineRam)
  string(REPLACE " " ";" programParts "${program}")
  list(GET programParts 0 programText)
  list(GET programParts 1 programRam)

  math(EXPR costText "${programText} - ${baselineText}")
  math(EXPR costRam "${programRam} - ${baselineRam}")
  message("| -${opt} | ${cpu} | ${label} | ${costText} | ${costRam} |")
  set(${resultVar} "ok" PARENT_SCOPE)
endfunction()


# Reads the sizeof of the objects from the compiler: the declarations of the incomplete Show fail to compile, and the diagnostic
# names each value. Fails the script when the compile passes or a value is missing.
function(eepromSizeObjects cpu)
  vhalSizeFloatFlags(floatFlags "${cpu}")
  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${vhalSizeFlags} "-Os" "-mcpu=${cpu}" ${floatFlags} ${vhalSizeIncludes}
      -fsyntax-only "${vhalSizeDir}/SizeObjects.cpp"
    RESULT_VARIABLE compileResult
    ERROR_VARIABLE compileErr
    OUTPUT_QUIET)
  if(compileResult EQUAL 0)
    message(FATAL_ERROR "SizeObjects.cpp compiled: the sizeof probe must fail to compile")
  endif()

  string(REPLACE "\r" "" compileErr "${compileErr}")
  string(REGEX MATCH "Show<([0-9]+)> showRecordU32" matchedRecord "${compileErr}")
  set(recordSize "${CMAKE_MATCH_1}")
  string(REGEX MATCH "Show<([0-9]+)> showI2cEeprom" matchedEeprom "${compileErr}")
  set(i2cEepromSize "${CMAKE_MATCH_1}")
  if(matchedRecord STREQUAL "" OR matchedEeprom STREQUAL "")
    message("${compileErr}")
    message(FATAL_ERROR "SizeObjects.cpp: the sizeof of Record<uint32> or AT24C256C was not in the compiler output")
  endif()

  set(eepromSizeOfRecord_${cpu} "${recordSize}" PARENT_SCOPE)
  set(eepromSizeOfI2cEeprom_${cpu} "${i2cEepromSize}" PARENT_SCOPE)
endfunction()


set(eepromSizeFailures 0)

message("")
message("| Optimisation | CPU | Program | Text | RAM |")
message("|---|---|---|---:|---:|")

foreach(opt IN LISTS eepromSizeOptimisations)
  foreach(cpu IN LISTS eepromSizeCpus)
    vhalSizeProgram(baseline "${opt}" "${cpu}" "baseline-${opt}-${cpu}" "${vhalSizeDir}/SizeBaseline.cpp")
    if(baseline STREQUAL "failed")
      math(EXPR eepromSizeFailures "${eepromSizeFailures} + 1")
      continue()
    endif()

    set(rows
      "i2c-eeprom|I2cEeprom driver alone|${vhalSizeDir}/SizeI2cEeprom.cpp"
      "i2c-eeprom-record|I2cEeprom with Record<T>|${vhalSizeDir}/SizeI2cEepromRecord.cpp"
      "spi-eeprom|SpiEeprom driver alone|${vhalSizeDir}/SizeSpiEeprom.cpp"
      "record-stub|Record<T> over a stub memory|${vhalSizeDir}/SizeRecordStub.cpp")

    foreach(row IN LISTS rows)
      string(REPLACE "|" ";" rowParts "${row}")
      list(GET rowParts 0 rowName)
      list(GET rowParts 1 rowLabel)
      list(GET rowParts 2 rowSource)

      eepromSizeRow(rowResult "${opt}" "${cpu}" "${baseline}" "${rowLabel}" "${rowName}" "${rowSource}")
      if(rowResult STREQUAL "failed")
        math(EXPR eepromSizeFailures "${eepromSizeFailures} + 1")
      endif()
    endforeach()
  endforeach()
endforeach()

foreach(cpu IN LISTS eepromSizeCpus)
  eepromSizeObjects("${cpu}")
endforeach()

message("")
message("The sizeof of the RAM objects at -Os, in bytes:")
message("")
message("| Object | Cortex-M0+ | Cortex-M4 |")
message("|---|---:|---:|")
message("| AT24C256C | ${eepromSizeOfI2cEeprom_cortex-m0plus} | ${eepromSizeOfI2cEeprom_cortex-m4} |")
message("| Record<uint32> | ${eepromSizeOfRecord_cortex-m0plus} | ${eepromSizeOfRecord_cortex-m4} |")

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE armVersionOut
  ERROR_QUIET)
string(REPLACE "\r" "" armVersionOut "${armVersionOut}")
string(REGEX MATCH "^[^\n]*" armVersionLine "${armVersionOut}")
message("${armVersionLine}")

if(eepromSizeFailures GREATER 0)
  message(FATAL_ERROR "${eepromSizeFailures} I2cEeprom size program(s) failed to build")
endif()
