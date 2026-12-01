# Measures what the state-space block costs on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a
# probe program minus the baseline program of its sample type, which runs the same loop with the block replaced by the identity, so the
# row is the block's own code and state, with the loop's summation of the output. The float rows run on float and the double row on
# double. The script prints a markdown table, and it fails when a text cost grows above its limit, or a program does not build. It
# prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the state-space size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common/Utilities/Math/Control/StateSpace/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

# The probes: name, its baseline, and the label of the row.
set(stateSpaceRows
  "ss1_float|base_float|One state, float, scalar Update (smallest configuration)"
  "ss4_float|base_float|Four states, two inputs, two outputs, feedback and reference, float (largest configuration)"
  "ss4_double|base_double|Four states, two inputs, two outputs, feedback and reference, double")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script.
set(stateSpaceLimit_ss1_float_cortex-m4 104)
set(stateSpaceLimit_ss1_float_cortex-m0plus 1208)
set(stateSpaceLimit_ss4_float_cortex-m4 672)
set(stateSpaceLimit_ss4_float_cortex-m0plus 2944)
set(stateSpaceLimit_ss4_double_cortex-m4 1192)
set(stateSpaceLimit_ss4_double_cortex-m0plus 5148)

set(stateSpaceFailures 0)
set(stateSpaceCpus cortex-m4 cortex-m0plus)
set(stateSpaceProbes base_float base_double ss1_float ss4_float ss4_double)

foreach(cpu IN LISTS stateSpaceCpus)
  foreach(probe IN LISTS stateSpaceProbes)
    vhalSizeProgram(measured Os "${cpu}" "${probe}-${cpu}" "${vhalSizeDir}/${probe}.cpp")
    if(measured STREQUAL "failed")
      math(EXPR stateSpaceFailures "${stateSpaceFailures} + 1")
      set(measured-${probe}-${cpu} "failed")
    else()
      set(measured-${probe}-${cpu} "${measured}")
    endif()
  endforeach()
endforeach()

message("")
message("### State-space block, cost against the baseline of the same sample type, -Os")
message("")
message("| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")

foreach(row IN LISTS stateSpaceRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 probe)
  list(GET rowParts 1 baseline)
  list(GET rowParts 2 label)

  set(line "| ${label}")
  foreach(cpu IN LISTS stateSpaceCpus)
    if(measured-${probe}-${cpu} STREQUAL "failed" OR measured-${baseline}-${cpu} STREQUAL "failed")
      math(EXPR stateSpaceFailures "${stateSpaceFailures} + 1")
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

    if(DEFINED stateSpaceLimit_${probe}_${cpu} AND costText GREATER stateSpaceLimit_${probe}_${cpu})
      message("LIMIT EXCEEDED: ${probe} on ${cpu}: ${costText} bytes of text, the limit is ${stateSpaceLimit_${probe}_${cpu}}")
      math(EXPR stateSpaceFailures "${stateSpaceFailures} + 1")
    endif()
  endforeach()
  string(APPEND line " |")
  message("${line}")
endforeach()

if(stateSpaceFailures GREATER 0)
  message(FATAL_ERROR "The state-space size table has ${stateSpaceFailures} failed programs or exceeded limits")
endif()
