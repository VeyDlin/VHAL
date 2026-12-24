# Measures what Vector, String and the pool allocator cost on a Cortex-M0+ and a Cortex-M4, in bytes of text and of RAM, at -Os. Each cost is a program
# minus the baseline of the same CPU, which makes the same call with no container. RAM is data plus bss.
#
# The script prints a markdown table, then the toolchain. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or
# older than GCC 14. It fails when a program does not build.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(memoryArmVersion)
if(memoryArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the container size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")

set(memorySizeCpus cortex-m0plus cortex-m4)


# One row: the text and the RAM of a program minus the baseline of its CPU. Sets resultVar to "ok" when the row is printed, or to
# "failed" when a program does not build.
function(memorySizeRow resultVar cpu baseline label name source)
  vhalSizeProgram(program Os "${cpu}" "${name}-${cpu}" "${source}" ${ARGN})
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
  message("| ${cpu} | ${label} | ${costText} | ${costRam} |")
  set(${resultVar} "ok" PARENT_SCOPE)
endfunction()


set(memorySizeFailures 0)

message("")
message("| CPU | Program | Text | RAM |")
message("|---|---|---:|---:|")

foreach(cpu IN LISTS memorySizeCpus)
  vhalSizeProgram(baseline Os "${cpu}" "baseline-${cpu}" "${vhalSizeDir}/SizeBaseline.cpp")
  if(baseline STREQUAL "failed")
    math(EXPR memorySizeFailures "${memorySizeFailures} + 1")
    continue()
  endif()

  set(rows
    "vectorInside|Vector<int, 8>, Inside|${vhalSizeDir}/SizeVectorInside.cpp"
    "vectorAdapter|Vector<int, 8, FromHeap<>>|${vhalSizeDir}/SizeVectorAdapter.cpp"
    "vectorDirect|Vector<int, 8, FromHeap<Heap<>>>|${vhalSizeDir}/SizeVectorDirect.cpp"
    "vectorExternal|Vector<int, 8, External>|${vhalSizeDir}/SizeVectorExternal.cpp"
    "stringInside|String<8>, Inside|${vhalSizeDir}/SizeStringInside.cpp"
    "stringAdapter|String<8, FromHeap<>>|${vhalSizeDir}/SizeStringAdapter.cpp"
    "stringDirect|String<8, FromHeap<Heap<>>>|${vhalSizeDir}/SizeStringDirect.cpp"
    "stringExternal|String<8, External>|${vhalSizeDir}/SizeStringExternal.cpp"
    "poolAdapter|PoolAllocator<32, 2>, IAllocator|${vhalSizeDir}/SizePoolAdapter.cpp"
    "managedAdapter|Vector<int, 8, FromHeap<>>, ManagedHeap|${vhalSizeDir}/SizeVectorManaged.cpp")

  foreach(row IN LISTS rows)
    string(REPLACE "|" ";" rowParts "${row}")
    list(GET rowParts 0 rowName)
    list(GET rowParts 1 rowLabel)
    list(GET rowParts 2 rowSource)

    memorySizeRow(rowResult "${cpu}" "${baseline}" "${rowLabel}" "${rowName}" "${rowSource}")

    if(rowResult STREQUAL "failed")
      math(EXPR memorySizeFailures "${memorySizeFailures} + 1")
    endif()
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

if(memorySizeFailures GREATER 0)
  message(FATAL_ERROR "${memorySizeFailures} container size program(s) failed to build")
endif()
