# Measures what the ADRC block costs on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a probe
# program minus the baseline program, which runs the same loop with the block replaced by the identity, so the row is the block's own
# code and state, with the loop's summation of the output. The script prints a markdown table, and it fails when a text cost grows above
# its limit, or a program does not build. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the ADRC size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common/Utilities/Math/Control/Adrc/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

# The probes: name, its baseline, and the label of the row.
set(adrcRows
  "adrc1_float|base_float|First order, float, the proportional law and the observer (smallest configuration)"
  "adrc2_float|base_float|Second order, float, output limits and output rate limit (typical configuration)"
  "adrc4_float|base_float|Second order, float, output limits, rate limit and disturbance clamp (largest configuration)")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script.
set(adrcLimit_adrc1_float_cortex-m4 104)
set(adrcLimit_adrc1_float_cortex-m0plus 2452)
set(adrcLimit_adrc2_float_cortex-m4 232)
set(adrcLimit_adrc2_float_cortex-m0plus 3172)
set(adrcLimit_adrc4_float_cortex-m4 268)
set(adrcLimit_adrc4_float_cortex-m0plus 3216)

set(adrcFailures 0)
set(adrcCpus cortex-m4 cortex-m0plus)
set(adrcProbes base_float adrc1_float adrc2_float adrc4_float)

foreach(cpu IN LISTS adrcCpus)
  foreach(probe IN LISTS adrcProbes)
    vhalSizeProgram(measured Os "${cpu}" "${probe}-${cpu}" "${vhalSizeDir}/${probe}.cpp")
    if(measured STREQUAL "failed")
      math(EXPR adrcFailures "${adrcFailures} + 1")
      set(measured-${probe}-${cpu} "failed")
    else()
      set(measured-${probe}-${cpu} "${measured}")
    endif()
  endforeach()
endforeach()

message("")
message("### ADRC block, cost against the baseline of the same sample type, -Os")
message("")
message("| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")

foreach(row IN LISTS adrcRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 probe)
  list(GET rowParts 1 baseline)
  list(GET rowParts 2 label)

  set(line "| ${label}")
  foreach(cpu IN LISTS adrcCpus)
    if(measured-${probe}-${cpu} STREQUAL "failed" OR measured-${baseline}-${cpu} STREQUAL "failed")
      math(EXPR adrcFailures "${adrcFailures} + 1")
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

    if(DEFINED adrcLimit_${probe}_${cpu} AND costText GREATER adrcLimit_${probe}_${cpu})
      message("LIMIT EXCEEDED: ${probe} on ${cpu}: ${costText} bytes of text, the limit is ${adrcLimit_${probe}_${cpu}}")
      math(EXPR adrcFailures "${adrcFailures} + 1")
    endif()
  endforeach()
  string(APPEND line " |")
  message("${line}")
endforeach()

if(adrcFailures GREATER 0)
  message(FATAL_ERROR "The ADRC size table has ${adrcFailures} failed programs or exceeded limits")
endif()
