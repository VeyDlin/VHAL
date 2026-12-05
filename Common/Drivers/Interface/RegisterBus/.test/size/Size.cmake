# Measures the interpreter per op set and the vendor instance on a Cortex-M0+ and a Cortex-M4 at -Os, in bytes of text and RAM. Each
# row is a program minus the baseline of the same CPU: the baseline makes the same bus and System calls, so their bodies cancel and
# the row is the RunScript instance and its row data. The script prints a markdown table. It prints VHAL_SKIP and passes when the
# ARM compiler is absent or older than GCC 14, and fails when a program does not build.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(registerScriptArmVersion)
if(registerScriptArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the interpreter size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${vhalSizeDir}"
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")

set(registerScriptCpus cortex-m0plus cortex-m4)
set(registerScriptRows
  "SizeWrite|Write, one row|${vhalSizeDir}/SizeWrite.cpp"
  "SizeWriteDelay|Write and Delay|${vhalSizeDir}/SizeWriteDelay.cpp"
  "SizeVendor|WriteList and Delay (vendor table)|${vhalSizeDir}/SizeVendor.cpp"
  "SizeFull|all ten ops|${vhalSizeDir}/SizeFull.cpp"
  "SizeImageSlot|Write from an image slot|${vhalSizeDir}/SizeImageSlot.cpp"
  "SizeImageRun|BurstRead into an image run|${vhalSizeDir}/SizeImageRun.cpp")

set(registerScriptFailures 0)

message("")
message("| CPU | Instance | Text | RAM |")
message("|---|---|---:|---:|")

foreach(cpu IN LISTS registerScriptCpus)
  vhalSizeProgram(baseline Os "${cpu}" "baseline-${cpu}" "${vhalSizeDir}/SizeBaseline.cpp")
  if(baseline STREQUAL "failed")
    math(EXPR registerScriptFailures "${registerScriptFailures} + 1")
    continue()
  endif()

  string(REPLACE " " ";" baselineParts "${baseline}")
  list(GET baselineParts 0 baselineText)
  list(GET baselineParts 1 baselineRam)

  foreach(row IN LISTS registerScriptRows)
    string(REPLACE "|" ";" rowParts "${row}")
    list(GET rowParts 0 rowName)
    list(GET rowParts 1 rowLabel)
    list(GET rowParts 2 rowSource)

    vhalSizeProgram(program Os "${cpu}" "${rowName}-${cpu}" "${rowSource}")
    if(program STREQUAL "failed")
      math(EXPR registerScriptFailures "${registerScriptFailures} + 1")
      continue()
    endif()

    string(REPLACE " " ";" programParts "${program}")
    list(GET programParts 0 programText)
    list(GET programParts 1 programRam)
    math(EXPR costText "${programText} - ${baselineText}")
    math(EXPR costRam "${programRam} - ${baselineRam}")
    message("| ${cpu} | ${rowLabel} | ${costText} | ${costRam} |")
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

if(registerScriptFailures GREATER 0)
  message(FATAL_ERROR "${registerScriptFailures} interpreter size program(s) failed to build")
endif()
