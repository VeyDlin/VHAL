# Measures what the super-twisting block costs on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a
# probe program minus the baseline program, which runs the same loop with the block replaced by the identity, so the row is the block's
# own code and state. The script prints a markdown table, and it fails when a text cost grows above its limit, or a program does not
# build. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the super-twisting size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common/Utilities/Math/Control/SlidingMode/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

# The probes: name, its baseline, and the label of the row.
set(stRows
  "st1_float|base_float|Smallest: the two gains as given, fixed rate (float)"
  "st2_float|base_float|Largest: perturbation bound, output limits, output rate limit (float)")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script. The limits are set from the first measured run and never widened afterwards.
set(stLimit_st1_float_cortex-m4 112)
set(stLimit_st1_float_cortex-m0plus 3824)
set(stLimit_st2_float_cortex-m4 200)
set(stLimit_st2_float_cortex-m0plus 3952)

set(stFailures 0)
set(stCpus cortex-m4 cortex-m0plus)
set(stProbes base_float st1_float st2_float)

foreach(cpu IN LISTS stCpus)
  foreach(probe IN LISTS stProbes)
    vhalSizeProgram(measured Os "${cpu}" "${probe}-${cpu}" "${vhalSizeDir}/${probe}.cpp")
    if(measured STREQUAL "failed")
      math(EXPR stFailures "${stFailures} + 1")
      set(measured-${probe}-${cpu} "failed")
    else()
      set(measured-${probe}-${cpu} "${measured}")
    endif()
  endforeach()
endforeach()

message("")
message("### Super-twisting block, cost against the baseline of the same sample type, -Os")
message("")
message("| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")

foreach(row IN LISTS stRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 probe)
  list(GET rowParts 1 baseline)
  list(GET rowParts 2 label)

  set(line "| ${label}")
  foreach(cpu IN LISTS stCpus)
    if(measured-${probe}-${cpu} STREQUAL "failed" OR measured-${baseline}-${cpu} STREQUAL "failed")
      math(EXPR stFailures "${stFailures} + 1")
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

    if(DEFINED stLimit_${probe}_${cpu} AND costText GREATER stLimit_${probe}_${cpu})
      message("LIMIT EXCEEDED: ${probe} on ${cpu}: ${costText} bytes of text, the limit is ${stLimit_${probe}_${cpu}}")
      math(EXPR stFailures "${stFailures} + 1")
    endif()
  endforeach()
  string(APPEND line " |")
  message("${line}")
endforeach()

if(stFailures GREATER 0)
  message(FATAL_ERROR "The super-twisting size table has ${stFailures} failed programs or exceeded limits")
endif()
