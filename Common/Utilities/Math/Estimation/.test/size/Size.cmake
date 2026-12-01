# Measures what the estimators cost on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a
# program with the case minus the baseline program, which runs the same loop with the case replaced by the identity, so the table
# gives the cost of the case and not of the loop. Text is the code and the constant tables; RAM is data plus bss, which holds the
# state of the case. The script prints a markdown table, and it fails when a text cost grows above its limit, or a program does not
# build. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

set(vhalSizeIncludes
  -I "${vhalSizeDir}/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the estimator size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")



# The rows: case | label.
set(estimationSizeRows
  "1|PLL, float (second order, bandwidth and damping, rate 10 kHz)"
  "2|PLL, float (with the acceleration feedforward)"
  "3|Disturbance observer, float (first-order Q, rate 10 kHz)"
  "4|Disturbance observer, float (second-order Q, rate 10 kHz)"
  "5|Kalman, float (two states, one measurement, no control)"
  "6|Kalman, float (two states, one measurement, with a control input)"
  "7|Kalman, float (with a control input and the Joseph covariance form)"
  "8|Kalman, float (with a control input and the steady gain)"
  "9|Extended Kalman, float (two states, one output, the model and the Jacobian)"
  "10|Extended Kalman, float (the same with the Joseph covariance form)"
  "11|Levant, float (first order, rate 10 kHz)"
  "12|Mahony, float (gyro and accelerometer, proportional and integral gain)"
  "13|Mahony, float (gyro bias and magnetometer)"
  "14|Madgwick, float (accelerometer, the gradient step with beta)"
  "15|Madgwick, float (accelerometer and magnetometer, MARG)"
  "16|Levant, float (second order, rate 10 kHz)"
  "17|Mahony, float (gyro bias, no magnetometer)")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script. The RAM of a row is its state, which the rows print and do not limit.
set(vhalSizeLimit_1_cortex_m4 216)
set(vhalSizeLimit_1_cortex_m0plus 3060)
set(vhalSizeLimit_2_cortex_m4 276)
set(vhalSizeLimit_2_cortex_m0plus 3108)
set(vhalSizeLimit_3_cortex_m4 180)
set(vhalSizeLimit_3_cortex_m0plus 2512)
set(vhalSizeLimit_4_cortex_m4 204)
set(vhalSizeLimit_4_cortex_m0plus 2556)
set(vhalSizeLimit_5_cortex_m4 788)
set(vhalSizeLimit_5_cortex_m0plus 4320)
set(vhalSizeLimit_6_cortex_m4 920)
set(vhalSizeLimit_6_cortex_m0plus 4396)
set(vhalSizeLimit_7_cortex_m4 1128)
set(vhalSizeLimit_7_cortex_m0plus 4568)
set(vhalSizeLimit_8_cortex_m4 312)
set(vhalSizeLimit_8_cortex_m0plus 2544)
set(vhalSizeLimit_9_cortex_m4 700)
set(vhalSizeLimit_9_cortex_m0plus 4304)
set(vhalSizeLimit_10_cortex_m4 960)
set(vhalSizeLimit_10_cortex_m0plus 4484)
set(vhalSizeLimit_11_cortex_m4 152)
set(vhalSizeLimit_11_cortex_m0plus 3884)
set(vhalSizeLimit_12_cortex_m4 900)
set(vhalSizeLimit_12_cortex_m0plus 4992)
set(vhalSizeLimit_13_cortex_m4 1124)
set(vhalSizeLimit_13_cortex_m0plus 5532)
set(vhalSizeLimit_14_cortex_m4 1088)
set(vhalSizeLimit_14_cortex_m0plus 5320)
set(vhalSizeLimit_15_cortex_m4 1692)
set(vhalSizeLimit_15_cortex_m0plus 6072)
set(vhalSizeLimit_16_cortex_m4 484)
set(vhalSizeLimit_16_cortex_m0plus 5000)
set(vhalSizeLimit_17_cortex_m4 972)
set(vhalSizeLimit_17_cortex_m0plus 5100)

set(estimationSizeFailures 0)
set(estimationSizeBaselines)

# The baselines, one per CPU.
foreach(cpu IN ITEMS cortex-m4 cortex-m0plus)
  vhalSizeProgram(baseline "Os" "${cpu}" "baseline-${cpu}" "${vhalSizeDir}/SizeCases.cpp" -DSIZE_CASE=0)
  if(baseline STREQUAL "failed")
    math(EXPR estimationSizeFailures "${estimationSizeFailures} + 1")
    set(baselineStatus-${cpu} "failed")
  else()
    string(REPLACE " " ";" baselineParts "${baseline}")
    list(GET baselineParts 0 baselineText)
    list(GET baselineParts 1 baselineRam)
    set(baselineStatus-${cpu} "ok")
    set(baselineText-${cpu} "${baselineText}")
    set(baselineRam-${cpu} "${baselineRam}")
  endif()
endforeach()

message("")
message("### Estimators, cost against the baseline of the same program, -Os")
message("")
message("| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")

foreach(row IN LISTS estimationSizeRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 caseNumber)
  list(GET rowParts 1 label)

  set(line "| ${label}")
  foreach(cpu IN ITEMS cortex-m4 cortex-m0plus)
    vhalSizeProgram(program "Os" "${cpu}" "case-${caseNumber}-${cpu}" "${vhalSizeDir}/SizeCases.cpp" -DSIZE_CASE=${caseNumber})
    if(program STREQUAL "failed" OR NOT baselineStatus-${cpu} STREQUAL "ok")
      math(EXPR estimationSizeFailures "${estimationSizeFailures} + 1")
      string(APPEND line " | failed | failed")
      continue()
    endif()

    string(REPLACE " " ";" programParts "${program}")
    list(GET programParts 0 programText)
    list(GET programParts 1 programRam)
    math(EXPR costText "${programText} - ${baselineText-${cpu}}")
    math(EXPR costRam "${programRam} - ${baselineRam-${cpu}}")

    string(REPLACE "-" "_" cpuKey "${cpu}")
    if(NOT DEFINED vhalSizeLimit_${caseNumber}_${cpuKey})
      message("NO LIMIT: case ${caseNumber} ${cpu} is ${costText} bytes of text")
      math(EXPR estimationSizeFailures "${estimationSizeFailures} + 1")
    elseif(${costText} GREATER ${vhalSizeLimit_${caseNumber}_${cpuKey}})
      message("OVER LIMIT: case ${caseNumber} ${cpu} is ${costText} bytes of text, the limit is ${vhalSizeLimit_${caseNumber}_${cpuKey}}")
      math(EXPR estimationSizeFailures "${estimationSizeFailures} + 1")
    endif()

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

if(estimationSizeFailures GREATER 0)
  message(FATAL_ERROR "${estimationSizeFailures} estimator size check(s) failed")
endif()
