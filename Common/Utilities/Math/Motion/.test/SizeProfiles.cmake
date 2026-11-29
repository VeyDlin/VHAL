# Measures what the motion blocks cost on a Cortex-M4 (with its single-precision FPU, the hard-float ABI) and on a Cortex-M0+ (no FPU),
# in bytes. Each .cpp of size/ is one configuration: its name gives the target (m4_ or m0_). A m4_ probe defines SizeRun on floats, and an
# m0_ probe defines SizeRunRaw on the raw values of IQ<24>, so that the table holds no conversion of a float. Each probe is linked with the
# entry of its kind (SizeMain.cpp or SizeMainRaw.cpp), and a row is the linked image of the probe minus the image of the entry linked with
# the baseline of its kind (SizeBaseline.cpp or SizeBaselineRaw.cpp). So the table gives the cost of the block and the shared library code
# it reaches (the square root of SquareRoot.h, cbrt and the float helpers), and not of the entry. Text is the flash cost, and RAM is the data plus bss of the image: the C library's math
# keeps its error state there, so a probe that takes a square root shows that state. The script fails when a probe does not build. It
# prints the VHAL_SKIP marker and returns when the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(sizeDir "${CMAKE_CURRENT_LIST_DIR}/size")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(armVersion)
if(armVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the motion probe sizes were not run")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(commonFlags -std=gnu++23 -mthumb -fno-rtti -fno-exceptions -Os -ffunction-sections -fdata-sections -Wall -Wextra -Werror)
vhalSizeFloatFlags(m4FloatFlags cortex-m4)
set(m4Flags ${commonFlags} -mcpu=cortex-m4 ${m4FloatFlags})
set(m0Flags ${commonFlags} -mcpu=cortex-m0plus)
set(probeIncludes -I "${VHAL_ROOT}/Common")


# Pads a value with spaces on the right to the width, for the name column.
function(sizePadRight resultVar value width)
  string(LENGTH "${value}" valueLength)
  math(EXPR padCount "${width} - ${valueLength}")
  set(padding "")
  if(padCount GREATER 0)
    string(REPEAT " " ${padCount} padding)
  endif()
  set(${resultVar} "${value}${padding}" PARENT_SCOPE)
endfunction()


# Pads a value with spaces on the left to the width, for the number columns.
function(sizePadLeft resultVar value width)
  string(LENGTH "${value}" valueLength)
  math(EXPR padCount "${width} - ${valueLength}")
  set(padding "")
  if(padCount GREATER 0)
    string(REPEAT " " ${padCount} padding)
  endif()
  set(${resultVar} "${padding}${value}" PARENT_SCOPE)
endfunction()


# Prints one row of the table: the name in 22 columns, then text and ram in 8 columns each.
function(sizeRow name text ram)
  sizePadRight(nameCell "${name}" 22)
  sizePadLeft(textCell "${text}" 8)
  sizePadLeft(ramCell "${ram}" 8)
  message("${nameCell} ${textCell} ${ramCell}")
endfunction()


# Links one image: the entry object, the object of the source, and the linker flags of the vhalSize frame. Sets resultVar to "text ram"
# of the image, or fails the script when a step fails. The baseline is the object of the source, the entry's own object is the entry.
function(sizeLinkImage resultVar name flags entry source)
  set(entryObject "${VHAL_WORK_DIR}/entry-${name}.o")
  set(object "${VHAL_WORK_DIR}/${name}.o")
  set(image "${VHAL_WORK_DIR}/${name}.elf")

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${flags} ${probeIncludes} -c -o "${entryObject}" "${entry}"
    RESULT_VARIABLE entryResult
    ERROR_VARIABLE entryErr
    OUTPUT_QUIET)
  if(NOT entryResult EQUAL 0)
    message("${entryErr}")
    message(FATAL_ERROR "BUILD FAILED: the entry for ${name}")
  endif()

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${flags} ${probeIncludes} -c -o "${object}" "${source}"
    RESULT_VARIABLE objectResult
    ERROR_VARIABLE objectErr
    OUTPUT_QUIET)
  if(NOT objectResult EQUAL 0)
    message("${objectErr}")
    message(FATAL_ERROR "BUILD FAILED: ${name}")
  endif()

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${flags} "${entryObject}" "${object}" -o "${image}" ${vhalSizeLinkFlags}
    RESULT_VARIABLE linkResult
    ERROR_VARIABLE linkErr
    OUTPUT_QUIET)
  if(NOT linkResult EQUAL 0)
    message("${linkErr}")
    message(FATAL_ERROR "LINK FAILED: ${name}")
  endif()

  vhalSizeImage(measured "${image}")
  set(${resultVar} "${measured}" PARENT_SCOPE)
endfunction()


# The baseline of one target: its entry linked with its baseline. Sets resultVar to "text ram".
function(sizeBaselineOf resultVar target flags entry baseline)
  sizeLinkImage(measured "baseline-${target}" "${flags}" "${entry}" "${baseline}")
  set(${resultVar} "${measured}" PARENT_SCOPE)
endfunction()


sizeBaselineOf(baselineM4 m4 "${m4Flags}" "${CMAKE_CURRENT_LIST_DIR}/SizeMain.cpp" "${CMAKE_CURRENT_LIST_DIR}/SizeBaseline.cpp")
sizeBaselineOf(baselineM0 m0 "${m0Flags}" "${CMAKE_CURRENT_LIST_DIR}/SizeMainRaw.cpp" "${CMAKE_CURRENT_LIST_DIR}/SizeBaselineRaw.cpp")

string(REPLACE " " ";" baselineM4Fields "${baselineM4}")
list(GET baselineM4Fields 0 baseM4Text)
list(GET baselineM4Fields 1 baseM4Ram)
string(REPLACE " " ";" baselineM0Fields "${baselineM0}")
list(GET baselineM0Fields 0 baseM0Text)
list(GET baselineM0Fields 1 baseM0Ram)

sizeRow(probe text ram)

file(GLOB probeSources "${sizeDir}/*.cpp")
list(SORT probeSources)

foreach(source IN LISTS probeSources)
  get_filename_component(name "${source}" NAME_WE)

  if(name MATCHES "^m4_")
    set(flags "${m4Flags}")
    set(entry "${CMAKE_CURRENT_LIST_DIR}/SizeMain.cpp")
    set(baseText ${baseM4Text})
    set(baseRam ${baseM4Ram})
  elseif(name MATCHES "^m0_")
    set(flags "${m0Flags}")
    set(entry "${CMAKE_CURRENT_LIST_DIR}/SizeMainRaw.cpp")
    set(baseText ${baseM0Text})
    set(baseRam ${baseM0Ram})
  else()
    message(FATAL_ERROR "size probe ${name} has no m4_ or m0_ prefix")
  endif()

  sizeLinkImage(measured "${name}" "${flags}" "${entry}" "${source}")
  string(REPLACE " " ";" measuredFields "${measured}")
  list(GET measuredFields 0 measuredText)
  list(GET measuredFields 1 measuredRam)
  math(EXPR text "${measuredText} - ${baseText}")
  math(EXPR ram "${measuredRam} - ${baseRam}")
  sizeRow("${name}" "${text}" "${ram}")
endforeach()

