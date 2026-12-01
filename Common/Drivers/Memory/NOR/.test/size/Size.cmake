# Measures what the raw contract, the SPI NOR driver, its 4-byte policy and the block adapter cost on a Cortex-M0+ and a Cortex-M4, at
# -Os, in bytes of text and of RAM. Each cost is a program minus the baseline of the same CPU, which makes the same entry with no
# driver. RAM is data plus bss: a static block adapter shows its 4 KB buffer as RAM. The rows are the design's probes 1, 2, 3 and 6:
# the contract alone, the driver on the plain bus, the adapter over the driver, and the 4-byte policy on a stacked part.
#
# The script prints a markdown table, then the toolchain. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or
# older than GCC 14. It fails when a program does not build.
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


# One row: the text and the RAM of a program minus the baseline of its CPU. Sets resultVar to "ok" when the row is printed, or to
# "failed" when a program does not build.
function(norSizeRow resultVar opt cpu baseline label name source)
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
      "spiNor34|SpiNor<Address3> and SpiNor<Address4>|${vhalSizeDir}/SizeSpiNor34.cpp"
      "directRead|one read through the adapter's calls|${vhalSizeDir}/SizeDirect.cpp"
      "busRead|one read through SpiFlashBus|${vhalSizeDir}/SizeBus.cpp")

    foreach(row IN LISTS rows)
      string(REPLACE "|" ";" rowParts "${row}")
      list(GET rowParts 0 rowName)
      list(GET rowParts 1 rowLabel)
      list(GET rowParts 2 rowSource)

      norSizeRow(rowResult "${opt}" "${cpu}" "${baseline}" "${rowLabel}" "${rowName}" "${rowSource}")

      if(rowResult STREQUAL "failed")
        math(EXPR norSizeFailures "${norSizeFailures} + 1")
      endif()
    endforeach()
  endforeach()
endforeach()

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
