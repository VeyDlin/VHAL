# Measures what the raw contract, the SPI NOR driver, its 4-byte policy, the block adapter and the mass storage function cost on a
# Cortex-M0+ and a Cortex-M4, at -Os, in bytes of text and of RAM. Each cost is a program minus the baseline of the same CPU, which
# makes the same entry with no driver, except the mass storage rows, which are minus the block adapter row of the same block size. RAM
# is data plus bss: a static block adapter shows its 4 KB buffer as RAM. The rows are the design's probes 1, 2, 3, 6, 9 and 10: the
# contract alone, the driver on the plain bus, the adapter over the driver at 512 and at 4096 bytes, the 4-byte policy on a stacked
# part, and the mass storage function over each block size. The second table is the sizeof of the RAM objects, read from the compiler.
# The probe also checks that the raw and driver images link no block or mass storage symbol, and that the driver image links no
# optional protection or block erase method.
#
# The script prints a markdown table, then the sizeof table, then the toolchain. It prints the VHAL_SKIP marker and passes when the ARM
# compiler is absent or older than GCC 14. It fails when a program does not build.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(norArmVersion)
if(norArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the NOR size table was not measured")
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

set(norSizeCpus cortex-m0plus cortex-m4)
set(norSizeOptimisations Os)


# One row: the text and the RAM of a program minus the baseline of its CPU, or minus the program of an earlier row when baseName is not
# empty. Sets resultVar to "ok" when the row is printed, or to "failed" when a program does not build. The measured program is kept as
# norProgram_<name>, for the rows that use it as their baseline.
function(norSizeRow resultVar opt cpu baseline label name source baseName)
  vhalSizeProgram(program "${opt}" "${cpu}" "${name}-${opt}-${cpu}" "${source}")
  if(program STREQUAL "failed")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  if(baseName STREQUAL "")
    set(baseProgram "${baseline}")
  elseif(NOT DEFINED norProgram_${baseName})
    message("BUILD FAILED: ${name} needs the row ${baseName}")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  elseif("${norProgram_${baseName}}" STREQUAL "failed")
    message("BUILD FAILED: ${name} needs the row ${baseName}")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  else()
    set(baseProgram "${norProgram_${baseName}}")
  endif()

  string(REPLACE " " ";" baselineParts "${baseProgram}")
  list(GET baselineParts 0 baselineText)
  list(GET baselineParts 1 baselineRam)
  string(REPLACE " " ";" programParts "${program}")
  list(GET programParts 0 programText)
  list(GET programParts 1 programRam)

  math(EXPR costText "${programText} - ${baselineText}")
  math(EXPR costRam "${programRam} - ${baselineRam}")
  message("| -${opt} | ${cpu} | ${label} | ${costText} | ${costRam} |")
  set(norProgram_${name} "${program}" PARENT_SCOPE)
  set(${resultVar} "ok" PARENT_SCOPE)
endfunction()


# Reads the sizeof of the RAM objects from the compiler: each declaration of the incomplete Show in SizeObjects.cpp fails to compile,
# and its diagnostic names the value. Sets norSizeOf_<variable>_<cpu> to the number, and fails the script when the compile passes or a
# value is missing.
function(norSizeObjects cpu)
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
  foreach(variable IN ITEMS showRawFlashBlockDevice showMscFunction512 showMscFunction4096)
    string(REGEX MATCH "Show<([0-9]+)> ${variable}" matched "${compileErr}")
    if(matched STREQUAL "")
      message("${compileErr}")
      message(FATAL_ERROR "SizeObjects.cpp: the sizeof of ${variable} was not in the compiler output")
    endif()

    set(norSizeOf_${variable}_${cpu} "${CMAKE_MATCH_1}" PARENT_SCOPE)
  endforeach()
endfunction()


set(norSizeFailures 0)

message("")
message("| Optimisation | CPU | Program | Text | RAM |")
message("|---|---|---|---:|---:|")

foreach(opt IN LISTS norSizeOptimisations)
  foreach(cpu IN LISTS norSizeCpus)
    vhalSizeProgram(baseline "${opt}" "${cpu}" "baseline-${opt}-${cpu}" "${vhalSizeDir}/SizeBaseline.cpp")
    if(baseline STREQUAL "failed")
      math(EXPR norSizeFailures "${norSizeFailures} + 1")
      continue()
    endif()

    set(rows
      "raw|raw contract, IRawFlash alone|${vhalSizeDir}/SizeRaw.cpp"
      "spiNor3|SpiNor<Address3> on the plain bus|${vhalSizeDir}/SizeSpiNor3.cpp"
      "spiNor3Block|SpiNor<Address3> with the 512 B block adapter|${vhalSizeDir}/SizeSpiNor3Block.cpp"
      "spiNor3Block4096|SpiNor<Address3> with the 4096 B block adapter|${vhalSizeDir}/SizeSpiNor3Block4096.cpp"
      "msc512|MscFunction<512> over the 512 B block adapter|${vhalSizeDir}/SizeMsc512.cpp|spiNor3Block"
      "msc4096|MscFunction<4096> over the 4096 B block adapter|${vhalSizeDir}/SizeMsc4096.cpp|spiNor3Block4096"
      "spiNor34|SpiNor<Address3> and SpiNor<Address4>|${vhalSizeDir}/SizeSpiNor34.cpp"
      "discover|SpiNorSfdp::Discover, then SpiNor<Address3> on the built part|${vhalSizeDir}/SizeDiscover.cpp"
      "directRead|one read through the adapter's calls|${vhalSizeDir}/SizeDirect.cpp"
      "busRead|one read through SpiFlashBus|${vhalSizeDir}/SizeBus.cpp")

    foreach(row IN LISTS rows)
      string(REPLACE "|" ";" rowParts "${row}")
      list(GET rowParts 0 rowName)
      list(GET rowParts 1 rowLabel)
      list(GET rowParts 2 rowSource)
      set(rowBase "")
      list(LENGTH rowParts rowPartCount)
      if(rowPartCount GREATER 3)
        list(GET rowParts 3 rowBase)
      endif()

      norSizeRow(rowResult "${opt}" "${cpu}" "${baseline}" "${rowLabel}" "${rowName}" "${rowSource}" "${rowBase}")

      if(rowResult STREQUAL "failed")
        math(EXPR norSizeFailures "${norSizeFailures} + 1")
      endif()
    endforeach()

    # Probe: a build of the raw contract alone, and one with the driver, links no block adapter or mass storage symbol. A user of
    # those layers pays nothing for the adapter.
    execute_process(
      COMMAND "${VHAL_ARM_CXX}" -print-prog-name=nm
      OUTPUT_VARIABLE norNm
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET)
    if(norNm STREQUAL "" OR norNm STREQUAL "nm")
      message("VHAL_SKIP: the nm of the ARM toolchain was not found: the no-block-symbol probe of ${cpu} was not run")
    else()
      foreach(row IN ITEMS raw spiNor3)
        if("${norProgram_${row}}" STREQUAL "failed")
          continue()
        endif()

        execute_process(
          COMMAND "${norNm}" -C "${VHAL_WORK_DIR}/${row}-Os-${cpu}.elf"
          RESULT_VARIABLE norNmResult
          OUTPUT_VARIABLE norNmOut
          ERROR_QUIET)
        if(NOT norNmResult EQUAL 0)
          message(FATAL_ERROR "${norNm} could not read the ${row} image of ${cpu}")
        endif()
        if(norNmOut MATCHES "RawFlashBlockDevice|MscFunction")
          message(FATAL_ERROR "The ${row} image of ${cpu} links a block adapter or mass storage symbol")
        endif()
        if(row STREQUAL "spiNor3" AND norNmOut MATCHES "SetProtection|EraseBlock32|EraseBlock64")
          message(FATAL_ERROR "The spiNor3 image of ${cpu} links an optional protection or block erase method")
        endif()
      endforeach()
    endif()
  endforeach()
endforeach()

foreach(cpu IN LISTS norSizeCpus)
  norSizeObjects("${cpu}")
endforeach()

message("")
message("The sizeof of the RAM objects at -Os, in bytes:")
message("")
message("| Object | Cortex-M0+ | Cortex-M4 |")
message("|---|---:|---:|")
message("| RawFlashBlockDevice, any block size | ${norSizeOf_showRawFlashBlockDevice_cortex-m0plus} | ${norSizeOf_showRawFlashBlockDevice_cortex-m4} |")
message("| MscFunction<512> | ${norSizeOf_showMscFunction512_cortex-m0plus} | ${norSizeOf_showMscFunction512_cortex-m4} |")
message("| MscFunction<4096> | ${norSizeOf_showMscFunction4096_cortex-m0plus} | ${norSizeOf_showMscFunction4096_cortex-m4} |")
message("")
message("The block adapter's sizeof is the same at both block sizes: its 4 KB buffer is a member either way.")

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE armVersionOut
  ERROR_QUIET)
string(REPLACE "\r" "" armVersionOut "${armVersionOut}")
string(REGEX MATCH "^[^\n]*" armVersionLine "${armVersionOut}")
message("${armVersionLine}")

if(norSizeFailures GREATER 0)
  message(FATAL_ERROR "${norSizeFailures} NOR size program(s) failed to build")
endif()
