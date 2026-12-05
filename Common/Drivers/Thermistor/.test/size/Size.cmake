# Measures what one read of each curve kind costs on a Cortex-M0+ and a Cortex-M4 at -Os, in bytes of text and RAM, and shows that
# the compile-time threshold adds no code at run time. Each cost is a probe minus the baseline program of the same CPU. The
# threshold probe evaluates the curve and the divider at build time; its row shows the code that reaches the run time, and the
# probe after the table checks that the threshold image links no thermistor function and no libm logarithm or exponential.
#
# The script prints a markdown table and the toolchain. It prints the VHAL_SKIP marker and passes when the ARM compiler is absent or
# older than GCC 14. It fails when a program does not build or the threshold image links curve code.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(thermistorArmVersion)
if(thermistorArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the thermistor size table was not measured")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(vhalSizeIncludes
  -I "${VHAL_ROOT}/Common")

set(thermistorCpus cortex-m4 cortex-m0plus)
set(thermistorProbes baseline betaRead tableRead threshold)
set(thermistorRows
  "betaRead|baseline|Beta read, one Temperature"
  "tableRead|baseline|Table read, one Temperature"
  "threshold|baseline|Threshold code, a constant")

vhalSizeTable(
  "Thermistor"
  "The cost of one read and of a constant threshold at -Os, in bytes."
  "${thermistorCpus}"
  "${thermistorProbes}"
  "${thermistorRows}"
  "thermistorLimit")

# The threshold row is zero text on both CPUs: the curve and the division are evaluated at build time, and only the constant
# reaches the image. The table constant itself may stay in flash, which the text column counts, so a zero there is the proof that
# no curve function and no libm logarithm or exponential is linked.

message("")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" --version
  OUTPUT_VARIABLE armVersionOut
  ERROR_QUIET)
string(REPLACE "\r" "" armVersionOut "${armVersionOut}")
string(REGEX MATCH "^[^\n]*" armVersionLine "${armVersionOut}")
message("${armVersionLine}")
