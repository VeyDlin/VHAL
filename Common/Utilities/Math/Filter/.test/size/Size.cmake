# Measures what the filter sections and their filters cost on a Cortex-M4 (hard FPU, FPv4-SP) and a Cortex-M0+ (no FPU), at -Os, in bytes.
# Each row is a program with the case minus the baseline program, which runs the same loop with the case replaced by the identity, so
# the table gives the cost of the case and not of the loop. Text is the code and the constant tables; RAM is data plus bss, which holds
# the state of the case. The float cases run on float and the IQ cases on IQ<24>, which are the sample types of the rows. The script
# prints a markdown table, and it fails when a text cost grows above its limit, or a program does not build. It prints the VHAL_SKIP
# marker and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the filter size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(filterSizeFlags -std=c++23 -mthumb -Os -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -Wall -Wextra -Werror)
set(filterSizeLinkFlags -Wl,--gc-sections --specs=nano.specs --specs=nosys.specs)
set(filterSizeIncludes -I "${vhalSizeDir}/shim" -I "${VHAL_ROOT}/Periphery" -I "${VHAL_ROOT}/Common")


# The CPU flags: the M4 has the single-precision FPU, the M0+ has none.
function(filterSizeCpu resultVar cpu)
  if(cpu STREQUAL "cortex-m4")
    set(${resultVar} -mcpu=cortex-m4 -mfloat-abi=hard -mfpu=fpv4-sp-d16 PARENT_SCOPE)
  else()
    set(${resultVar} -mcpu=cortex-m0plus -mfloat-abi=soft PARENT_SCOPE)
  endif()
endfunction()


# Builds one image: the main, then the case with the defines given after the source. Sets resultVar to "text ram", or to "failed".
function(filterSizeImage resultVar cpu name source)
  filterSizeCpu(cpuFlags "${cpu}")
  set(mainObject "${VHAL_WORK_DIR}/main-${cpu}.o")
  set(objectFile "${VHAL_WORK_DIR}/${name}.o")
  set(image "${VHAL_WORK_DIR}/${name}.elf")

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${filterSizeFlags} ${cpuFlags} ${filterSizeIncludes} -c -o "${mainObject}" "${vhalSizeDir}/SizeMain.cpp"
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
    COMMAND "${VHAL_ARM_CXX}" ${filterSizeFlags} ${cpuFlags} ${filterSizeIncludes} ${ARGN} -c -o "${objectFile}" "${source}"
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
    COMMAND "${VHAL_ARM_CXX}" -mthumb -Os ${cpuFlags} "${mainObject}" "${objectFile}" -o "${image}" ${filterSizeLinkFlags}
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


# The rows: case | sample type (float or iq) | label. Case 0 is the baseline of its sample type.
set(filterSizeRows
  "1|float|Biquad section, float (trapezoidal state-variable, constant coefficients)"
  "2|float|Biquad section, float (direct form II, constant coefficients, for comparison)"
  "4|float|Biquad design at run time, low-pass (Tangent)"
  "5|float|Biquad design at run time, peaking (Tangent and Exponential)"
  "15|float|BiquadCascade of two run-time low-pass sections"
  "14|float|FirstOrderSection, float (Tustin, constant coefficients)"
  "6|float|MedianFilter, 5 samples"
  "17|float|MedianFilter, 3 samples"
  "18|float|MedianFilter, 15 samples"
  "7|float|MovingAverage, 8 samples (float re-summation)"
  "9|float|DeadZone, asymmetric window (-0.2, 1.0)"
  "10|float|TimeProportional, 100 ticks"
  "13|float|BurstFiring, 40 half-cycles"
  "3|iq|Biquad section, IQ<24> (direct form I, constant coefficients)"
  "16|iq|Biquad design at run time, IQ<24> signal and IQ<27> coefficients, low-pass"
  "19|iq|FirstOrderSection, IQ<24> (direct form I, Tustin, constant coefficients)"
  "8|iq|MovingAverage, IQ<24>, 8 samples"
  "11|iq|MedianFilter, IQ<24>, 5 samples"
  "12|iq|TimeProportional, IQ<24>, 100 ticks"
  "20|iq|BurstFiring, IQ<24>, 40 half-cycles")

# The text limits of the rows in bytes of cost, per CPU: the measured costs of the build, which is deterministic. A row over its limit
# fails the script. The RAM of a row is its state, which the rows print and do not limit.
set(vhalSizeLimit_1_cortex_m4 104)
set(vhalSizeLimit_1_cortex_m0plus 2452)
set(vhalSizeLimit_2_cortex_m4 84)
set(vhalSizeLimit_2_cortex_m0plus 2408)
set(vhalSizeLimit_3_cortex_m4 228)
set(vhalSizeLimit_3_cortex_m0plus 376)
set(vhalSizeLimit_4_cortex_m4 1036)
set(vhalSizeLimit_4_cortex_m0plus 5320)
set(vhalSizeLimit_5_cortex_m4 1240)
set(vhalSizeLimit_5_cortex_m0plus 5608)
set(vhalSizeLimit_6_cortex_m4 176)
set(vhalSizeLimit_6_cortex_m0plus 1024)
set(vhalSizeLimit_7_cortex_m4 84)
set(vhalSizeLimit_7_cortex_m0plus 2360)
set(vhalSizeLimit_8_cortex_m4 188)
set(vhalSizeLimit_8_cortex_m0plus 312)
set(vhalSizeLimit_9_cortex_m4 56)
set(vhalSizeLimit_9_cortex_m0plus 2872)
set(vhalSizeLimit_10_cortex_m4 104)
set(vhalSizeLimit_10_cortex_m0plus 2960)
set(vhalSizeLimit_11_cortex_m4 128)
set(vhalSizeLimit_11_cortex_m0plus 412)
set(vhalSizeLimit_12_cortex_m4 76)
set(vhalSizeLimit_12_cortex_m0plus 176)
set(vhalSizeLimit_13_cortex_m4 100)
set(vhalSizeLimit_13_cortex_m0plus 2960)
set(vhalSizeLimit_14_cortex_m4 72)
set(vhalSizeLimit_14_cortex_m0plus 2360)
set(vhalSizeLimit_15_cortex_m4 2288)
set(vhalSizeLimit_15_cortex_m0plus 6936)
set(vhalSizeLimit_16_cortex_m4 1488)
set(vhalSizeLimit_16_cortex_m0plus 6748)
set(vhalSizeLimit_17_cortex_m4 200)
set(vhalSizeLimit_17_cortex_m0plus 1048)
set(vhalSizeLimit_18_cortex_m4 176)
set(vhalSizeLimit_18_cortex_m0plus 1024)
set(vhalSizeLimit_19_cortex_m4 232)
set(vhalSizeLimit_19_cortex_m0plus 364)
set(vhalSizeLimit_20_cortex_m4 80)
set(vhalSizeLimit_20_cortex_m0plus 180)

set(filterSizeFailures 0)
set(filterSizeBaselines)

# The baselines, one per sample type and CPU.
foreach(cpu IN ITEMS cortex-m4 cortex-m0plus)
  foreach(sample IN ITEMS float iq)
    if(sample STREQUAL "iq")
      set(sampleDefine 1)
    else()
      set(sampleDefine 0)
    endif()
    filterSizeImage(baseline "${cpu}" "baseline-${sample}-${cpu}" "${vhalSizeDir}/SizeCases.cpp" -DSIZE_CASE=0 -DSIZE_IQ=${sampleDefine})
    if(baseline STREQUAL "failed")
      math(EXPR filterSizeFailures "${filterSizeFailures} + 1")
      set(baselineStatus-${sample}-${cpu} "failed")
    else()
      string(REPLACE " " ";" baselineParts "${baseline}")
      list(GET baselineParts 0 baselineText)
      list(GET baselineParts 1 baselineRam)
      set(baselineStatus-${sample}-${cpu} "ok")
      set(baselineText-${sample}-${cpu} "${baselineText}")
      set(baselineRam-${sample}-${cpu} "${baselineRam}")
    endif()
  endforeach()
endforeach()

message("")
message("### Filter sections, cost against the baseline of the same sample type, -Os")
message("")
message("| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |")
message("|---|---:|---:|---:|---:|")

foreach(row IN LISTS filterSizeRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 caseNumber)
  list(GET rowParts 1 sample)
  list(GET rowParts 2 label)

  if(sample STREQUAL "iq")
    set(sampleDefine 1)
  else()
    set(sampleDefine 0)
  endif()

  set(line "| ${label}")
  foreach(cpu IN ITEMS cortex-m4 cortex-m0plus)
    filterSizeImage(program "${cpu}" "case-${caseNumber}-${sample}-${cpu}" "${vhalSizeDir}/SizeCases.cpp" -DSIZE_CASE=${caseNumber} -DSIZE_IQ=${sampleDefine})
    if(program STREQUAL "failed" OR NOT baselineStatus-${sample}-${cpu} STREQUAL "ok")
      math(EXPR filterSizeFailures "${filterSizeFailures} + 1")
      string(APPEND line " | failed | failed")
      continue()
    endif()

    string(REPLACE " " ";" programParts "${program}")
    list(GET programParts 0 programText)
    list(GET programParts 1 programRam)
    math(EXPR costText "${programText} - ${baselineText-${sample}-${cpu}}")
    math(EXPR costRam "${programRam} - ${baselineRam-${sample}-${cpu}}")

    string(REPLACE "-" "_" cpuKey "${cpu}")
    if(NOT DEFINED vhalSizeLimit_${caseNumber}_${cpuKey})
      message("NO LIMIT: case ${caseNumber} ${cpu} is ${costText} bytes of text")
      math(EXPR filterSizeFailures "${filterSizeFailures} + 1")
    elseif(${costText} GREATER ${vhalSizeLimit_${caseNumber}_${cpuKey}})
      message("OVER LIMIT: case ${caseNumber} ${cpu} is ${costText} bytes of text, the limit is ${vhalSizeLimit_${caseNumber}_${cpuKey}}")
      math(EXPR filterSizeFailures "${filterSizeFailures} + 1")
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

if(filterSizeFailures GREATER 0)
  message(FATAL_ERROR "${filterSizeFailures} filter size check(s) failed")
endif()
