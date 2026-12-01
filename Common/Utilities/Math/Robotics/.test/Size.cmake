# Measures what each robotics block costs (the differential drive, the splines, the quintic segment and the path followers) on a Cortex-M4 (with its
# single-precision FPU, the hard-float ABI) and on a Cortex-M0+ (no FPU, the float forms in software), in bytes. Each .cpp of size/ is one configuration: its name gives the target (m4_ or m0_). Each probe
# is linked with SizeMain.cpp, and a row is the linked image of the probe minus the image of SizeMain.cpp linked with SizeBaseline.cpp
# for the same target. So the table gives the block and the shared library code it reaches, not the entry. Text is the flash cost, and
# RAM is the data plus bss of the image. The script fails when a probe does not build. It prints the VHAL_SKIP marker and returns when
# the ARM compiler is absent or older than GCC 14.
cmake_minimum_required(VERSION 3.25)

set(sizeDir "${CMAKE_CURRENT_LIST_DIR}/size")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(armVersion)
if(armVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the robotics probe sizes were not run")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(commonFlags -std=gnu++23 -mthumb -fno-rtti -fno-exceptions -Os -ffunction-sections -fdata-sections -Wall -Wextra -Werror)
vhalSizeFloatFlags(m4FloatFlags cortex-m4)
set(m4Flags ${commonFlags} -mcpu=cortex-m4 ${m4FloatFlags})
set(m0Flags ${commonFlags} -mcpu=cortex-m0plus)
set(probeIncludes -I "${VHAL_ROOT}/Common")
set(entry "${CMAKE_CURRENT_LIST_DIR}/SizeMain.cpp")
set(baseline "${CMAKE_CURRENT_LIST_DIR}/SizeBaseline.cpp")


# Compiles one source for a target and returns its object path. Fails the script when the compile fails.
function(sizeCompile resultVar flags source name)
  set(object "${VHAL_WORK_DIR}/${name}.o")
  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${flags} ${probeIncludes} -c -o "${object}" "${source}"
    RESULT_VARIABLE compileResult
    ERROR_VARIABLE compileErr
    OUTPUT_QUIET)
  if(NOT compileResult EQUAL 0)
    message("${compileErr}")
    message(FATAL_ERROR "BUILD FAILED: ${name}")
  endif()
  set(${resultVar} "${object}" PARENT_SCOPE)
endfunction()


# Links an entry object with one object and returns "text ram" of the image.
function(sizeImage resultVar flags entryObject object name)
  set(image "${VHAL_WORK_DIR}/${name}.elf")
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


foreach(target IN ITEMS m4 m0)
  if(target STREQUAL "m4")
    set(flags "${m4Flags}")
  else()
    set(flags "${m0Flags}")
  endif()

  sizeCompile(entryObject "${flags}" "${entry}" "entry-${target}")
  sizeCompile(baselineObject "${flags}" "${baseline}" "baseline-${target}")
  sizeImage(baselineMeasured "${flags}" "${entryObject}" "${baselineObject}" "baseline-${target}")
  string(REPLACE " " ";" baselineFields "${baselineMeasured}")
  list(GET baselineFields 0 baseText_${target})
  list(GET baselineFields 1 baseRam_${target})
  set(entryObject_${target} "${entryObject}")
endforeach()

message("probe text ram")

file(GLOB probeSources "${sizeDir}/*.cpp")
list(SORT probeSources)

foreach(source IN LISTS probeSources)
  get_filename_component(name "${source}" NAME_WE)

  if(name MATCHES "^m4_")
    set(target m4)
    set(flags "${m4Flags}")
  elseif(name MATCHES "^m0_")
    set(target m0)
    set(flags "${m0Flags}")
  else()
    message(FATAL_ERROR "size probe ${name} has no m4_ or m0_ prefix")
  endif()

  sizeCompile(probeObject "${flags}" "${source}" "${name}")
  sizeImage(measured "${flags}" "${entryObject_${target}}" "${probeObject}" "${name}")
  string(REPLACE " " ";" measuredFields "${measured}")
  list(GET measuredFields 0 measuredText)
  list(GET measuredFields 1 measuredRam)
  math(EXPR text "${measuredText} - ${baseText_${target}}")
  math(EXPR ram "${measuredRam} - ${baseRam_${target}}")
  message("${name} ${text} ${ram}")
endforeach()
