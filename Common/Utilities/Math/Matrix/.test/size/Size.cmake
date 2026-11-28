# Measures what the matrix core and the LU and Cholesky solvers cost on a Cortex-M4 with single and double precision, in bytes. Each row
# is a program that uses the operations of one size minus a baseline program with the same input and output and no matrix operation, so
# the table gives the cost of the operations and not of the surrounding code. Text is the code and the constant tables; RAM is data plus
# bss, which the operations keep none of except the C library block that the square root of the Cholesky factor uses. The script prints
# a markdown table, fails when a row grows above its text or RAM limit, and fails when a program does not build. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or older
# than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalArmVersion)
if(vhalArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the matrix size table was not measured")
  return()
endif()

set(vhalSizeIncludes -I "${vhalSizeDir}" -I "${VHAL_ROOT}/Common")

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")


# The cost of one row: the text and the RAM of the program minus those of the baseline with the same size and scalar. Sets resultVar to
# "text ram", or to "failed" when a program does not build.
function(vhalSizeRowCost resultVar kind source size scalar)
  set(name "${kind}-${size}-${scalar}")

  vhalSizeProgram(
    baseline "Os" "cortex-m4" "baseline-${name}" "${vhalSizeDir}/SizeBaseline.cpp"
    "-DSIZE_N=${size}" "-DSIZE_SCALAR=${scalar}")
  if(baseline STREQUAL "failed")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  vhalSizeProgram(
    program "Os" "cortex-m4" "${name}" "${vhalSizeDir}/${source}"
    "-DSIZE_N=${size}" "-DSIZE_SCALAR=${scalar}")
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


# The limits of each row, in bytes of text and of RAM. A row above a limit fails the script. The RAM of the Cholesky rows is the C
# library's impure data and stdio streams (_impure_data, 392 bytes), which the square root reaches through errno on its error path;
# any image that calls sqrt pays it once, not per factor.
set(vhalSizeLimit_MatrixCore_3_float 824)
set(vhalSizeLimit_MatrixCore_3_double 1148)
set(vhalSizeLimit_MatrixCore_6_float 828)
set(vhalSizeLimit_MatrixCore_6_double 1164)
set(vhalSizeLimit_LuFactor_3_float 1592)
set(vhalSizeLimit_LuFactor_3_double 2116)
set(vhalSizeLimit_LuFactor_6_float 1628)
set(vhalSizeLimit_LuFactor_6_double 2144)
set(vhalSizeLimit_CholeskyFactor_6_float 1836)
set(vhalSizeLimit_CholeskyFactor_6_double 2608)

set(vhalSizeRamLimit_CholeskyFactor_6_float 392)
set(vhalSizeRamLimit_CholeskyFactor_6_double 392)

message("")
message("| Operation | Size | Scalar | M4 text | M4 RAM |")
message("|---|---:|---|---:|---:|")

set(vhalSizeFailures 0)
set(vhalSizeRows
  "MatrixCore|MatrixCore.cpp|3|float"
  "MatrixCore|MatrixCore.cpp|3|double"
  "MatrixCore|MatrixCore.cpp|6|float"
  "MatrixCore|MatrixCore.cpp|6|double"
  "LuFactor|LuFactor.cpp|3|float"
  "LuFactor|LuFactor.cpp|3|double"
  "LuFactor|LuFactor.cpp|6|float"
  "LuFactor|LuFactor.cpp|6|double"
  "CholeskyFactor|CholeskyFactor.cpp|6|float"
  "CholeskyFactor|CholeskyFactor.cpp|6|double")

foreach(row IN LISTS vhalSizeRows)
  string(REPLACE "|" ";" rowParts "${row}")
  list(GET rowParts 0 kind)
  list(GET rowParts 1 source)
  list(GET rowParts 2 size)
  list(GET rowParts 3 scalar)

  vhalSizeRowCost(cost "${kind}" "${source}" "${size}" "${scalar}")
  if(cost STREQUAL "failed")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
    message("| ${kind} | ${size} | ${scalar} | failed | failed |")
    continue()
  endif()

  string(REPLACE " " ";" costParts "${cost}")
  list(GET costParts 0 costText)
  list(GET costParts 1 costRam)
  message("| ${kind} | ${size} | ${scalar} | ${costText} | ${costRam} |")

  set(limitName "vhalSizeLimit_${kind}_${size}_${scalar}")
  if(NOT DEFINED ${limitName})
    message("NO LIMIT: ${kind} ${size} ${scalar}")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
  elseif(${costText} GREATER ${${limitName}})
    message("OVER LIMIT: ${kind} ${size} ${scalar} is ${costText} bytes of text, the limit is ${${limitName}}")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
  endif()

  set(ramLimitName "vhalSizeRamLimit_${kind}_${size}_${scalar}")
  set(ramLimit 0)
  if(DEFINED ${ramLimitName})
    set(ramLimit ${${ramLimitName}})
  endif()
  if(costRam GREATER ramLimit)
    message("OVER RAM LIMIT: ${kind} ${size} ${scalar} is ${costRam} bytes of RAM, the limit is ${ramLimit}")
    math(EXPR vhalSizeFailures "${vhalSizeFailures} + 1")
  endif()
endforeach()

if(vhalSizeFailures GREATER 0)
  message(FATAL_ERROR "${vhalSizeFailures} row(s) failed")
endif()
