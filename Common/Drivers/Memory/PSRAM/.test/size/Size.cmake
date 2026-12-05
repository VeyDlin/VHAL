# Measures what the random-access memory contract and the serial PSRAM driver cost on a Cortex-M0+ and a Cortex-M4, at -Os, in
# bytes of text and of RAM. Each cost is a program minus the baseline of the same CPU, which makes the same entry with no driver.
# The contract row is the contract alone; the driver row adds the driver and the plain SPI bus. The second table is the sizeof of
# the driver, read from the compiler. The probe also checks that the contract image links no driver, and that the driver image
# links no NOR or block symbol, so a user of one layer pays nothing for the others.
#
# The script prints a markdown table, then the sizeof table, then the toolchain. It prints the VHAL_SKIP marker and passes when the
# ARM compiler is absent or older than GCC 14. It fails when a program does not build.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(psramArmVersion)
if(psramArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the PSRAM size table was not measured")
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

set(psramSizeCpus cortex-m0plus cortex-m4)
set(psramSizeOptimisations Os)


# One row: the text and the RAM of a program minus the baseline of its CPU. Sets resultVar to "ok" when the row is printed, or to
# "failed" when a program does not build.
function(psramSizeRow resultVar opt cpu baseline label name source)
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
  set(psramProgram_${name} "${program}" PARENT_SCOPE)
  set(${resultVar} "ok" PARENT_SCOPE)
endfunction()


# Reads the sizeof of the RAM object from the compiler: the declaration of the incomplete Show fails to compile, and its diagnostic
# names the value. Fails the script when the compile passes or the value is missing.
function(psramSizeObjects cpu)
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
  string(REGEX MATCH "Show<([0-9]+)> showSpiPsram" matched "${compileErr}")
  if(matched STREQUAL "")
    message("${compileErr}")
    message(FATAL_ERROR "SizeObjects.cpp: the sizeof of SpiPsram was not in the compiler output")
  endif()

  set(psramSizeOfSpiPsram_${cpu} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()


set(psramSizeFailures 0)

message("")
message("| Optimisation | CPU | Program | Text | RAM |")
message("|---|---|---|---:|---:|")

foreach(opt IN LISTS psramSizeOptimisations)
  foreach(cpu IN LISTS psramSizeCpus)
    vhalSizeProgram(baseline "${opt}" "${cpu}" "baseline-${opt}-${cpu}" "${vhalSizeDir}/SizeBaseline.cpp")
    if(baseline STREQUAL "failed")
      math(EXPR psramSizeFailures "${psramSizeFailures} + 1")
      continue()
    endif()

    set(rows
      "contract|IRandomAccessMemory alone|${vhalSizeDir}/SizeContract.cpp"
      "psram|SpiPsram on the plain bus|${vhalSizeDir}/SizeSpiPsram.cpp")

    foreach(row IN LISTS rows)
      string(REPLACE "|" ";" rowParts "${row}")
      list(GET rowParts 0 rowName)
      list(GET rowParts 1 rowLabel)
      list(GET rowParts 2 rowSource)

      psramSizeRow(rowResult "${opt}" "${cpu}" "${baseline}" "${rowLabel}" "${rowName}" "${rowSource}")
      if(rowResult STREQUAL "failed")
        math(EXPR psramSizeFailures "${psramSizeFailures} + 1")
      endif()
    endforeach()

    # Probe: the contract image links no driver, and the driver image links no NOR or block symbol.
    execute_process(
      COMMAND "${VHAL_ARM_CXX}" -print-prog-name=nm
      OUTPUT_VARIABLE psramNm
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET)
    if(psramNm STREQUAL "" OR psramNm STREQUAL "nm")
      message("VHAL_SKIP: the nm of the ARM toolchain was not found: the symbol probe of ${cpu} was not run")
    else()
      foreach(row IN ITEMS contract psram)
        if("${psramProgram_${row}}" STREQUAL "failed")
          continue()
        endif()

        execute_process(
          COMMAND "${psramNm}" -C "${VHAL_WORK_DIR}/${row}-Os-${cpu}.elf"
          RESULT_VARIABLE psramNmResult
          OUTPUT_VARIABLE psramNmOut
          ERROR_QUIET)
        if(NOT psramNmResult EQUAL 0)
          message(FATAL_ERROR "${psramNm} could not read the ${row} image of ${cpu}")
        endif()
        if(row STREQUAL "contract" AND psramNmOut MATCHES "SpiPsram")
          message(FATAL_ERROR "The contract image of ${cpu} links the PSRAM driver")
        endif()
        if(row STREQUAL "psram" AND psramNmOut MATCHES "SpiNor|RawFlashBlockDevice|MscFunction")
          message(FATAL_ERROR "The psram image of ${cpu} links a NOR or block symbol")
        endif()
      endforeach()
    endif()
  endforeach()
endforeach()

foreach(cpu IN LISTS psramSizeCpus)
  psramSizeObjects("${cpu}")
endforeach()

message("")
message("The sizeof of the RAM object at -Os, in bytes:")
message("")
message("| Object | Cortex-M0+ | Cortex-M4 |")
message("|---|---:|---:|")
message("| SpiPsram | ${psramSizeOfSpiPsram_cortex-m0plus} | ${psramSizeOfSpiPsram_cortex-m4} |")

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE armVersionOut
  ERROR_QUIET)
string(REPLACE "\r" "" armVersionOut "${armVersionOut}")
string(REGEX MATCH "^[^\n]*" armVersionLine "${armVersionOut}")
message("${armVersionLine}")

if(psramSizeFailures GREATER 0)
  message(FATAL_ERROR "${psramSizeFailures} PSRAM size program(s) failed to build")
endif()
