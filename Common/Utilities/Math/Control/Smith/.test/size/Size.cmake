# Measures what the Smith predictor costs on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a
# probe program minus a baseline program: the baseline is the PID controller alone, with the same configuration as the predictor's
# controller and the same measurements, so the row is the predictor's own code and state (the delay line, the model and its sections).
# The script prints a markdown table, and it fails when a text cost grows above its limit, or a program does not build. It prints the
# VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the Smith size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

# The probes: name, its baseline, and the label of the row.
set(smithRows
  "smith1_float|pid1_float|Smallest: first order, a delay of four periods, proportional (float)"
  "smith2_float|pid2_float|Largest: integrator, run-time delay setter, proportional-integral (float)")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script.
set(smithLimit_smith1_float_cortex-m4 176)
set(smithLimit_smith1_float_cortex-m0plus 208)
set(smithLimit_smith2_float_cortex-m4 264)
set(smithLimit_smith2_float_cortex-m0plus 328)

set(smithFailures 0)
set(smithCpus cortex-m4 cortex-m0plus)
set(smithProbes smith1_float smith2_float pid1_float pid2_float)

foreach(cpu IN LISTS smithCpus)
  foreach(probe IN LISTS smithProbes)
    vhalSizeProgram(measured Os "${cpu}" "${probe}-${cpu}" "${vhalSizeDir}/${probe}.cpp")
    if(measured STREQUAL "failed")
      math(EXPR smithFailures "${smithFailures} + 1")
      set(measured-${probe}-${cpu} "failed")
    else()
      set(measured-${probe}-${cpu} "${measured}")
    endif()
  endforeach()
endforeach()

message("")
message("### Smith predictor, cost against the PID alone with the same configuration, -Os")
message("")
message("| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")

foreach(row IN LISTS smithRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 probe)
  list(GET rowParts 1 baseline)
  list(GET rowParts 2 label)

  set(line "| ${label}")
  foreach(cpu IN LISTS smithCpus)
    if(measured-${probe}-${cpu} STREQUAL "failed" OR measured-${baseline}-${cpu} STREQUAL "failed")
      math(EXPR smithFailures "${smithFailures} + 1")
      string(APPEND line " | failed | failed")
      continue()
    endif()

    string(REPLACE " " ";" programParts "${measured-${probe}-${cpu}}")
    list(GET programParts 0 programText)
    list(GET programParts 1 programRam)
    string(REPLACE " " ";" baseParts "${measured-${baseline}-${cpu}}")
    list(GET baseParts 0 baseText)
    list(GET baseParts 1 baseRam)
    math(EXPR costText "${programText} - ${baseText}")
    math(EXPR costRam "${programRam} - ${baseRam}")
    string(APPEND line " | ${costText} | ${costRam}")

    if(DEFINED smithLimit_${probe}_${cpu} AND costText GREATER smithLimit_${probe}_${cpu})
      message("LIMIT EXCEEDED: ${probe} on ${cpu}: ${costText} bytes of text, the limit is ${smithLimit_${probe}_${cpu}}")
      math(EXPR smithFailures "${smithFailures} + 1")
    endif()
  endforeach()
  string(APPEND line " |")
  message("${line}")
endforeach()

if(smithFailures GREATER 0)
  message(FATAL_ERROR "The Smith size table has ${smithFailures} failed programs or exceeded limits")
endif()
