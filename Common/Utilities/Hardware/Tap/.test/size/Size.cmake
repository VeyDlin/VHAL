# Measures what the tap detector's queues cost on a Cortex-M0+ and a Cortex-M4, in bytes of text and of RAM, at -Os and -O2.
# Each cost is a program minus the baseline of the same optimisation and CPU, which makes the same call with no detector. RAM is data
# plus bss: the queues are static, so they show as RAM.
#
# The script prints a markdown table, then the toolchain. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or
# older than GCC 14. It fails when a program does not build.
cmake_minimum_required(VERSION 3.25)

set(tapSizeDir "${CMAKE_CURRENT_LIST_DIR}")
set(vhalSizeDir "${tapSizeDir}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(tapArmVersion)
if(tapArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the tap size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${tapSizeDir}/shim"
  -I "${tapSizeDir}"
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")

set(tapSizeCpus cortex-m0plus cortex-m4)
set(tapSizeOptimisations Os O2)

set(tapSizeFailures 0)

message("")
message("| Optimisation | CPU | Program | Text | RAM |")
message("|---|---|---|---:|---:|")

foreach(opt IN LISTS tapSizeOptimisations)
  foreach(cpu IN LISTS tapSizeCpus)
    vhalSizeProgram(baseline "${opt}" "${cpu}" "baseline-${opt}-${cpu}" "${tapSizeDir}/SizeBaseline.cpp")
    if(baseline STREQUAL "failed")
      math(EXPR tapSizeFailures "${tapSizeFailures} + 1")
      continue()
    endif()

    vhalSizeProgram(program "${opt}" "${cpu}" "tap-${opt}-${cpu}" "${tapSizeDir}/SizeTap.cpp")
    if(program STREQUAL "failed")
      math(EXPR tapSizeFailures "${tapSizeFailures} + 1")
      continue()
    endif()

    string(REPLACE " " ";" baselineParts "${baseline}")
    list(GET baselineParts 0 baselineText)
    list(GET baselineParts 1 baselineRam)
    string(REPLACE " " ";" programParts "${program}")
    list(GET programParts 0 programText)
    list(GET programParts 1 programRam)

    math(EXPR costText "${programText} - ${baselineText}")
    math(EXPR costRam "${programRam} - ${baselineRam}")
    message("| -${opt} | ${cpu} | TapDetector | ${costText} | ${costRam} |")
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

if(tapSizeFailures GREATER 0)
  message(FATAL_ERROR "${tapSizeFailures} tap size program(s) failed to build")
endif()
