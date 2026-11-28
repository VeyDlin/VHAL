# Measures what the quaternion product and the rotation of a vector cost on a Cortex-M4, in single and double precision, in bytes. Each row
# is a program with the operation minus a baseline program with the same input and output and no quaternion operation, so the table
# gives the cost of the operation and not of the surrounding code. Text is the code; RAM is data plus bss. The script prints a markdown
# table, fails when a row grows above its text or RAM limit, and fails when a program does not build. It prints the VHAL_SKIP marker and
# passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the quaternion size table was not measured")
  return()
endif()

set(vhalSizeIncludes -I "${vhalSizeDir}" -I "${VHAL_ROOT}/Common")

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")


# The cost of one row: the text and the RAM of the program minus those of the baseline with the same scalar. Sets resultVar to
# "text ram", or to "failed" when a program does not build.
function(vhalSizeRowCost resultVar kind source scalar)
  set(name "${kind}-${scalar}")

  vhalSizeProgram(
    baseline "Os" "cortex-m4" "baseline-${name}" "${vhalSizeDir}/SizeBaseline.cpp"
    "-DSIZE_SCALAR=${scalar}")
  if(baseline STREQUAL "failed")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  vhalSizeProgram(
    program "Os" "cortex-m4" "${name}" "${vhalSizeDir}/${source}"
    "-DSIZE_SCALAR=${scalar}")
  if(program STREQUAL "failed")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  string(REPLACE " " ";" baselineParts "${baseline}")
  list(GET baselineParts 0 baselineText)
  list(GET baselineParts 1 baselineRam)
  string(REPLACE " " ";" programParts "${program}")
  list(GET programParts 0 programText)
  list(GET programParts 1 programRam)

  math(EXPR costText "${programText} - ${baselineText}")
  math(EXPR costRam "${programRam} - ${baselineRam}")
  set(${resultVar} "${costText} ${costRam}" PARENT_SCOPE)
endfunction()


# The limits of each row, in bytes of text and of RAM. A row above a limit fails the script.
set(vhalSizeLimit_QuaternionProduct_float 188)
set(vhalSizeLimit_QuaternionProduct_double 1136)
set(vhalSizeLimit_QuaternionRotate_float 180)
set(vhalSizeLimit_QuaternionRotate_double 1104)

message("")
message("| Operation | Scalar | M4 text | M4 RAM |")
message("|---|---|---:|---:|")

set(vhalSizeFailures 0)
set(vhalSizeRows
  "QuaternionProduct|QuaternionProduct.cpp|float"
  "QuaternionProduct|QuaternionProduct.cpp|double"
  "QuaternionRotate|QuaternionRotate.cpp|float"
  "QuaternionRotate|QuaternionRotate.cpp|double")

foreach(row IN LISTS vhalSizeRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 kind)
  list(GET rowParts 1 source)
  list(GET rowParts 2 scalar)

  vhalSizeRowCost(cost "${kind}" "${source}" "${scalar}")
  if(cost STREQUAL "failed")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
    message("| ${kind} | ${scalar} | failed | failed |")
    continue()
  endif()

  string(REPLACE " " ";" costParts "${cost}")
  list(GET costParts 0 costText)
  list(GET costParts 1 costRam)
  message("| ${kind} | ${scalar} | ${costText} | ${costRam} |")

  set(limitName "vhalSizeLimit_${kind}_${scalar}")
  if(NOT DEFINED ${limitName})
    message("NO LIMIT: ${kind} ${scalar}")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
  elseif(${costText} GREATER ${${limitName}})
    message("OVER LIMIT: ${kind} ${scalar} is ${costText} bytes of text, the limit is ${${limitName}}")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
  endif()

  if(costRam GREATER 0)
    message("RAM NOT ZERO: ${kind} ${scalar} is ${costRam} bytes")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
  endif()
endforeach()

if(vhalSizeFailures GREATER 0)
  message(FATAL_ERROR "${vhalSizeFailures} row(s) failed")
endif()
