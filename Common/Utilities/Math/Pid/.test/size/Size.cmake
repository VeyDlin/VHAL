# Measures what the PID controller costs on a Cortex-M4 and a Cortex-M0+, in bytes, at -Os: the smallest PI (FixedRate), a PI with an
# integrator limit, output limits and an output rate limit (the clamp and rate row), the largest configuration (every module, a variable
# rate), and an IQ PI (iq24, the form for a Cortex-M0+ without an FPU). Each cost is the program minus the baseline, which has no
# controller and makes the same calls, so the table gives the cost of the controller. Text is the code and the constants; RAM is data plus
# bss, which holds the controller object. The script prints a markdown table and the toolchain. It fails when a program does not build,
# and it prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalPidArmVersion)
if(vhalPidArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the PID size table was not measured")
  return()
endif()

set(vhalSizeIncludes
  -I "${vhalSizeDir}"
  -I "${VHAL_ROOT}/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeFailures 0)

message("")
message("| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")

# The rows: the label and the configuration source, in the order of the table.
set(vhalSizeRows
  "smallest PI, FixedRate|SmallPi.cpp"
  "PI with integrator limit, output limits and output rate limit|ClampRatePi.cpp"
  "largest configuration: every module, variable rate|Largest.cpp"
  "IQ PI (iq24), FixedRate|IqPi.cpp")

foreach(cpu IN ITEMS cortex-m4 cortex-m0plus)
  vhalSizeProgram(baselineResult "Os" "${cpu}" "baseline-${cpu}" "${vhalSizeDir}/SizeBaseline.cpp")
  if(baselineResult STREQUAL "failed")
    message("BASELINE FAILED: ${cpu}")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
  endif()
  set(baseline_${cpu} "${baselineResult}")
endforeach()

foreach(row IN LISTS vhalSizeRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 rowLabel)
  list(GET rowParts 1 rowSource)
  set(line "| ${rowLabel}")

  foreach(cpu IN ITEMS cortex-m4 cortex-m0plus)
    string(REPLACE "-" "_" cpuKey "${cpu}")
    vhalSizeProgram(programResult "Os" "${cpu}" "${cpuKey}-${rowSource}" "${vhalSizeDir}/${rowSource}")
    if(programResult STREQUAL "failed" OR baseline_${cpu} STREQUAL "failed")
      math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
      string(APPEND line " | failed | failed")
      continue()
    endif()

    string(REPLACE " " ";" programParts "${programResult}")
    list(GET programParts 0 programText)
    list(GET programParts 1 programRam)
    string(REPLACE " " ";" baselineParts "${baseline_${cpu}}")
    list(GET baselineParts 0 baselineText)
    list(GET baselineParts 1 baselineRam)

    math(EXPR costText "${programText} - ${baselineText}")
    math(EXPR costRam "${programRam} - ${baselineRam}")
    string(APPEND line " | ${costText} | ${costRam}")
  endforeach()

  message("${line} |")
endforeach()

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE armVersionOut
  ERROR_QUIET)
string(REPLACE "\r" "" armVersionOut "${armVersionOut}")
string(REGEX MATCH "^[^\n]*" armVersionLine "${armVersionOut}")
message("Toolchain: ${armVersionLine}")

if(vhalSizeFailures GREATER 0)
  message(FATAL_ERROR "${vhalSizeFailures} PID size measurement(s) failed")
endif()
