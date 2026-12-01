# Measures what the compensation blocks cost, in bytes, on a Cortex-M4 with the single-precision FPU (hard float ABI), on a Cortex-M4
# with soft float (the same part with its FPU not used), and on a Cortex-M0+ (no FPU). Each .cpp of size/ is one configuration: its name
# gives the target and the float ABI (m4_ hard, m4s_ soft, m0_ soft). Each probe is linked with SizeMain.cpp, and a row is the linked image
# of the probe minus the image of the same entry linked with SizeBaseline.cpp under the same flags, so the table gives the cost of the
# block and the shared library code it reaches, and not of the entry. Text is the flash cost, and RAM is the data plus bss of the image.
# The script fails when a probe does not build. It prints the VHAL_SKIP marker and returns when the ARM compiler is absent or older than
# GCC 14.
cmake_minimum_required(VERSION 3.25)

set(sizeDir "${CMAKE_CURRENT_LIST_DIR}/size")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(armVersion)
if(armVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the compensation probe sizes were not run")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(commonFlags -std=gnu++23 -mthumb -fno-rtti -fno-exceptions -Os -ffunction-sections -fdata-sections -Wall -Wextra -Werror)
set(m4HardFlags ${commonFlags} -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard)
set(m4SoftFlags ${commonFlags} -mcpu=cortex-m4 -mfloat-abi=soft)
set(m0Flags ${commonFlags} -mcpu=cortex-m0plus -mfloat-abi=soft)
set(probeIncludes -I "${sizeDir}/shim" -I "${VHAL_ROOT}/Periphery" -I "${VHAL_ROOT}/Common")
set(entryMain "${CMAKE_CURRENT_LIST_DIR}/SizeMain.cpp")
set(entryBaseline "${CMAKE_CURRENT_LIST_DIR}/SizeBaseline.cpp")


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


# Links one image under the flags: the entry object, the object of the source, and the linker flags of the vhalSize frame. Sets resultVar
# to "text ram" of the image, or fails the script when a step fails.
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


# The baseline of one flag set: the entry linked with the baseline source. Sets resultVar to "text ram".
function(sizeBaselineOf resultVar target flags)
  sizeLinkImage(measured "baseline-${target}" "${flags}" "${entryMain}" "${entryBaseline}")
  set(${resultVar} "${measured}" PARENT_SCOPE)
endfunction()


sizeBaselineOf(baselineM4Hard m4hard "${m4HardFlags}")
sizeBaselineOf(baselineM4Soft m4soft "${m4SoftFlags}")
sizeBaselineOf(baselineM0 m0 "${m0Flags}")

sizeRow(probe text ram)

file(GLOB probeSources "${sizeDir}/*.cpp")
list(SORT probeSources)

foreach(source IN LISTS probeSources)
  get_filename_component(name "${source}" NAME_WE)

  if(name MATCHES "^m4_")
    set(flags "${m4HardFlags}")
    set(baseline "${baselineM4Hard}")
  elseif(name MATCHES "^m4s_")
    set(flags "${m4SoftFlags}")
    set(baseline "${baselineM4Soft}")
  elseif(name MATCHES "^m0_")
    set(flags "${m0Flags}")
    set(baseline "${baselineM0}")
  else()
    message(FATAL_ERROR "size probe ${name} has no m4_, m4s_ or m0_ prefix")
  endif()

  string(REPLACE " " ";" baselineFields "${baseline}")
  list(GET baselineFields 0 baseText)
  list(GET baselineFields 1 baseRam)

  sizeLinkImage(measured "${name}" "${flags}" "${entryMain}" "${source}")
  string(REPLACE " " ";" measuredFields "${measured}")
  list(GET measuredFields 0 measuredText)
  list(GET measuredFields 1 measuredRam)
  math(EXPR text "${measuredText} - ${baseText}")
  math(EXPR ram "${measuredRam} - ${baseRam}")
  sizeRow("${name}" "${text}" "${ram}")
endforeach()
