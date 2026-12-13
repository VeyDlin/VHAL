# Measures what the loop costs on a Cortex-M4 and a Cortex-M0+, in bytes, at -Os: the smallest loop in float with the sine and cosine
# of Math/Trig.h (the default), the same with the LibraryTrig option, and the smallest loop in IQ<24, 64>. Each cost is the program
# minus the baseline, which has no loop and makes the same calls. Text is the code and the constants; RAM is data plus bss, which
# holds the loop object.
# The script prints a markdown table and the toolchain. It fails when a program does not build, and it prints the VHAL_SKIP marker
# and passes when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(vhalFocArmVersion)
if(vhalFocArmVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the FOC loop size table was not measured")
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
  "smallest loop, float|SmallestFloat.cpp"
  "smallest loop, float, LibraryTrig|SmallestFloatLibraryTrig.cpp"
  "smallest loop, IQ<24, 64>|SmallestIq64.cpp"
  "smallest loop, float, space vector in place of the sine PWM|SmallestSpaceVector.cpp"
  "smallest loop, IQ<24, 64>, with bus voltage compensation|SmallestIq64Bus.cpp"
  "smallest loop, IQ<24, 64>, with two-shunt current sensing|SmallestIq64Sense.cpp"
  "smallest current loop with Mtpa, IQ<24, 64>|SmallestIq64Mtpa.cpp"
  "typical current loop, float, two PI controllers|SizeCurrentFloat.cpp"
  "typical current loop, IQ<24, 64>, two PI controllers|SizeCurrentIq64.cpp"
  "current loop with decoupling, IQ<24, 64>|SizeDecouplingIq64.cpp"
  "largest loop: current loop with decoupling, space vector, bus compensation, IQ<24, 64>|SizeCurrentLargest.cpp"
  "smallest speed track loop: position over speed on the voltage path, IQ<24, 64>|SizePositionScaleIq64.cpp"
  "typical speed loop, IQ<24, 64>, current loop and speed loop|SizeSpeedIq64.cpp"
  "largest loop: position over speed over current, decoupling, space vector, bus compensation, IQ<24, 64>|SizePositionLargestIq64.cpp"
  "current loop with Mtpa and decoupling, IQ<24, 64>|SizeMtpaDecouplingIq64.cpp"
  "typical field-weakening loop: current loop with Mtpa and field weakening, decoupling, IQ<24, 64>|SizeFieldIq64.cpp"
  "largest loop with Mtpa and field weakening: the largest loop above, IQ<24, 64>|SizeFieldLargestIq64.cpp"
  "resolver loop, IQ<24, 64>|ResolverIq64.cpp"
  "open loop, float|OpenLoopFloat.cpp"
  "alignment, absolute sensor, IQ<24, 64>|AlignmentIq64.cpp"
  "sensorless current loop, float, space vector: SensorlessSmo with CurrentSense, CurrentLoop and SpaceVector|SizeSensorlessFloat.cpp"
  "absolute-sensor current loop, float, space vector: the same chain with AbsoluteSensor (no observer)|SizeAbsoluteSpaceVectorFloat.cpp"
  "sensorless current loop, IQ<24, 64>, space vector: SensorlessSmo with CurrentSense, CurrentLoop and SpaceVector|SizeSensorlessIq64.cpp"
  "absolute-sensor current loop, IQ<24, 64>, space vector: the same chain with AbsoluteSensor (no observer)|SizeAbsoluteSpaceVectorIq64.cpp"
  "handover, float: OpenLoop start and SensorlessSmo run source, with CurrentSense, CurrentLoop, SpeedLoop and space vector|SizeHandoverSensorlessFloat.cpp"
  "handover, IQ<24, 64>: OpenLoop start and SensorlessSmo run source, with CurrentSense, CurrentLoop, SpeedLoop and space vector|SizeHandoverSensorlessIq64.cpp"
  "handover, float: OpenLoop start and AbsoluteSensor run source, with CurrentSense, CurrentLoop and space vector|SizeHandoverAbsoluteFloat.cpp")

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
  message(FATAL_ERROR "${vhalSizeFailures} FOC loop size measurement(s) failed")
endif()
