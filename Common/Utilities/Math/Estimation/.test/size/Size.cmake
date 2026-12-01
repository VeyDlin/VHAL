# Measures what the estimators cost on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes. Each row is a
# program with the case minus the baseline program, which runs the same loop with the case replaced by the identity, so the table
# gives the cost of the case and not of the loop. Text is the code and the constant tables; RAM is data plus bss, which holds the
# state of the case. The script prints a markdown table, and it fails when a text cost grows above its limit, or a program does not
# build. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(estimationSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the estimator size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(estimationSizeFlags -std=c++23 -mthumb -Os -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -Wall -Wextra -Werror)
set(estimationSizeLinkFlags -Wl,--gc-sections --specs=nano.specs --specs=nosys.specs)
set(estimationSizeIncludes -I "${estimationSizeDir}/shim" -I "${VHAL_ROOT}/Periphery" -I "${VHAL_ROOT}/Common")


# Builds one image: the main, then the case with the defines given after the source. Sets resultVar to "text ram", or to "failed".
function(estimationSizeImage resultVar cpu name source)
  vhalSizeFloatFlags(floatFlags "${cpu}")
  set(cpuFlags -mcpu=${cpu} ${floatFlags})
  set(mainObject "${VHAL_WORK_DIR}/main-${cpu}.o")
  set(objectFile "${VHAL_WORK_DIR}/${name}.o")
  set(image "${VHAL_WORK_DIR}/${name}.elf")

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${estimationSizeFlags} ${cpuFlags} ${estimationSizeIncludes} -c -o "${mainObject}" "${estimationSizeDir}/SizeMain.cpp"
    RESULT_VARIABLE mainResult
    ERROR_VARIABLE mainErr
    OUTPUT_QUIET)
  if(NOT mainResult EQUAL 0)
    message("BUILD FAILED: SizeMain.cpp for ${cpu}")
    message("${mainErr}")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${estimationSizeFlags} ${cpuFlags} ${estimationSizeIncludes} ${ARGN} -c -o "${objectFile}" "${source}"
    RESULT_VARIABLE objectResult
    ERROR_VARIABLE objectErr
    OUTPUT_QUIET)
  if(NOT objectResult EQUAL 0)
    message("BUILD FAILED: ${name} for ${cpu}")
    message("${objectErr}")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" -mthumb -Os ${cpuFlags} "${mainObject}" "${objectFile}" -o "${image}" ${estimationSizeLinkFlags}
    RESULT_VARIABLE linkResult
    ERROR_VARIABLE linkErr
    OUTPUT_QUIET)
  if(NOT linkResult EQUAL 0)
    message("${linkErr}")
    message("LINK FAILED: ${name} for ${cpu}")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  vhalSizeImage(measured "${image}")
  set(${resultVar} "${measured}" PARENT_SCOPE)
endfunction()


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
  "16|Levant, float (second order, rate 10 kHz)")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script. The RAM of a row is its state, which the rows print and do not limit.
set(vhalSizeLimit_1_cortex_m4 172)
set(vhalSizeLimit_1_cortex_m0plus 3040)
set(vhalSizeLimit_2_cortex_m4 228)
set(vhalSizeLimit_2_cortex_m0plus 3092)
set(vhalSizeLimit_3_cortex_m4 156)
set(vhalSizeLimit_3_cortex_m0plus 2484)
set(vhalSizeLimit_4_cortex_m4 180)
set(vhalSizeLimit_4_cortex_m0plus 2528)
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
set(vhalSizeLimit_12_cortex_m4 744)
set(vhalSizeLimit_12_cortex_m0plus 4952)
set(vhalSizeLimit_13_cortex_m4 1064)
set(vhalSizeLimit_13_cortex_m0plus 5484)
set(vhalSizeLimit_14_cortex_m4 1068)
set(vhalSizeLimit_14_cortex_m0plus 5304)
set(vhalSizeLimit_15_cortex_m4 1676)
set(vhalSizeLimit_15_cortex_m0plus 6080)
set(vhalSizeLimit_16_cortex_m4 484)
set(vhalSizeLimit_16_cortex_m0plus 5000)

set(estimationSizeFailures 0)
set(estimationSizeBaselines)

# The baselines, one per CPU.
foreach(cpu IN ITEMS cortex-m4 cortex-m0plus)
  estimationSizeImage(baseline "${cpu}" "baseline-${cpu}" "${estimationSizeDir}/SizeCases.cpp" -DSIZE_CASE=0)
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
    estimationSizeImage(program "${cpu}" "case-${caseNumber}-${cpu}" "${estimationSizeDir}/SizeCases.cpp" -DSIZE_CASE=${caseNumber})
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
