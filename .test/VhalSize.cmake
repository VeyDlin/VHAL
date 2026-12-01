# Shared by the size measurements of the modules. A size script includes this file, sets vhalSizeDir to its own folder and calls
# vhalSizeToolchainVersion first. vhal_size runs the script with VHAL_ARM_CXX (the ARM compiler), VHAL_ARM_SIZE (the size tool),
# VHAL_ROOT (the repository root) and VHAL_WORK_DIR (a folder for the objects and images, emptied by the script).
# The rows of a Cortex-M4 are measured with its single-precision FPU (vhalSizeFloatFlags), the part as it is used. The other CPUs
# get no float flags, so the float code of a row on them is the soft-float library of the compiler.
cmake_minimum_required(VERSION 3.25)

set(vhalSizeFlags
  -std=c++23 -mthumb -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -Wall -Wextra -Werror)
set(vhalSizeLinkFlags -Wl,--gc-sections --specs=nano.specs --specs=nosys.specs)


# Sets resultVar to the float flags of a CPU: the single-precision FPU of a Cortex-M4 (FPv4-SP, hard float ABI), and none for any
# other CPU. The link takes the same flags, so that the compiler picks the multilib of the hard float ABI.
function(vhalSizeFloatFlags resultVar cpu)
  if(cpu STREQUAL "cortex-m4")
    set(${resultVar} -mfpu=fpv4-sp-d16 -mfloat-abi=hard PARENT_SCOPE)
  else()
    set(${resultVar} "" PARENT_SCOPE)
  endif()
endfunction()


# Sets resultVar to the GCC version of the ARM compiler, or to an empty string when the compiler is absent or older than GCC 14.
function(vhalSizeToolchainVersion resultVar)
  execute_process(
    COMMAND "${VHAL_ARM_CXX}" -dumpfullversion
    RESULT_VARIABLE versionResult
    OUTPUT_VARIABLE version
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE)

  set(result "")
  if(versionResult EQUAL 0 AND version MATCHES "^[0-9]+")
    string(REGEX MATCH "^[0-9]+" major "${version}")
    if(NOT major LESS 14)
      set(result "${version}")
    endif()
  endif()

  set(${resultVar} "${result}" PARENT_SCOPE)
endfunction()


# Builds and links one image for the ARM target: the main of the optimisation and CPU, and the source with the defines given after
# it. Sets resultVar to "text ram" (the text, and the data plus bss, of the linked image as arm-none-eabi-size reads it), or to
# "failed" when a step fails. The compiler output of a failed step is printed.
function(vhalSizeProgram resultVar opt cpu name source)
  vhalSizeFloatFlags(floatFlags "${cpu}")
  set(mainObject "${VHAL_WORK_DIR}/main-${opt}-${cpu}.o")
  set(objectFile "${VHAL_WORK_DIR}/${name}.o")
  set(image "${VHAL_WORK_DIR}/${name}.elf")

  # The entry is vhalSizeMain when the script sets it, otherwise the SizeMain.cpp of the script's folder.
  if(DEFINED vhalSizeMain)
    set(mainSource "${vhalSizeMain}")
  else()
    set(mainSource "${vhalSizeDir}/SizeMain.cpp")
  endif()

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${vhalSizeFlags} "-${opt}" "-mcpu=${cpu}" ${floatFlags} ${vhalSizeIncludes}
      -c -o "${mainObject}" "${mainSource}"
    RESULT_VARIABLE mainResult
    ERROR_VARIABLE mainErr
    OUTPUT_QUIET)
  if(NOT mainResult EQUAL 0)
    message("BUILD FAILED: SizeMain.cpp for -${opt}, ${cpu}")
    message("${mainErr}")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${vhalSizeFlags} "-${opt}" "-mcpu=${cpu}" ${floatFlags} ${vhalSizeIncludes} ${ARGN}
      -c -o "${objectFile}" "${source}"
    RESULT_VARIABLE objectResult
    ERROR_VARIABLE objectErr
    OUTPUT_QUIET)
  if(NOT objectResult EQUAL 0)
    message("BUILD FAILED: ${name} for -${opt}, ${cpu}")
    message("${objectErr}")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  # The nosys and nano stubs of the C library warn that they are not implemented; the warnings are not printed.
  execute_process(
    COMMAND "${VHAL_ARM_CXX}" -mthumb "-${opt}" "-mcpu=${cpu}" ${floatFlags} "${mainObject}" "${objectFile}" -o "${image}" ${vhalSizeLinkFlags}
    RESULT_VARIABLE linkResult
    ERROR_VARIABLE linkErr
    OUTPUT_QUIET)
  if(NOT linkResult EQUAL 0)
    message("${linkErr}")
    message("LINK FAILED: ${name}")
    set(${resultVar} "failed" PARENT_SCOPE)
    return()
  endif()

  vhalSizeImage(measured "${image}")
  set(${resultVar} "${measured}" PARENT_SCOPE)
endfunction()


# Reads the text and the RAM (data plus bss) of a linked image with the size tool. Sets resultVar to "text ram". A failure of the size
# tool stops the script, because a missing reading would make the table wrong.
function(vhalSizeImage resultVar image)
  execute_process(
    COMMAND "${VHAL_ARM_SIZE}" --format=berkeley "${image}"
    RESULT_VARIABLE sizeResult
    OUTPUT_VARIABLE sizeOut
    ERROR_QUIET)
  if(NOT sizeResult EQUAL 0)
    message(FATAL_ERROR "${VHAL_ARM_SIZE} could not read ${image}")
  endif()

  string(REPLACE "\r" "" sizeOut "${sizeOut}")
  string(STRIP "${sizeOut}" sizeOut)
  string(REGEX MATCH "[^\n]*$" lastLine "${sizeOut}")
  string(REGEX MATCHALL "[0-9]+" numbers "${lastLine}")
  list(GET numbers 0 text)
  list(GET numbers 1 data)
  list(GET numbers 2 bss)
  math(EXPR ram "${data} + ${bss}")

  set(${resultVar} "${text} ${ram}" PARENT_SCOPE)
endfunction()


# Measures every probe on every CPU, then prints the cost table of the rows: a row's cost is its probe minus its baseline, in text and RAM,
# for each CPU. The caller sets vhalSizeDir (the folder of the probe sources, each <probe>.cpp) and vhalSizeIncludes. Arguments: the name
# of the module for the failure message, the table's title, the CPUs, the probes, the rows ("probe|baseline|label"), and the prefix of the
# text limits: <prefix>_<probe>_<cpu> in bytes, a probe without a limit is not checked. A failed program or an exceeded limit is counted,
# and the table ends with FATAL_ERROR when the count is not zero.
function(vhalSizeTable name title cpus probes rows limitPrefix)
  set(failures 0)
  foreach(cpu IN LISTS cpus)
    foreach(probe IN LISTS probes)
      vhalSizeProgram(measured Os "${cpu}" "${probe}-${cpu}" "${vhalSizeDir}/${probe}.cpp")
      if(measured STREQUAL "failed")
        math(EXPR failures "${failures} + 1")
        set(measured-${probe}-${cpu} "failed")
      else()
        set(measured-${probe}-${cpu} "${measured}")
      endif()
    endforeach()
  endforeach()

  message("")
  message("${title}")
  message("")
  message("| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |")
  message("|---|---:|---:|---:|---:|")

  foreach(row IN LISTS rows)
    string(REPLACE "|" ";" rowParts "${row}")
    list(GET rowParts 0 probe)
    list(GET rowParts 1 baseline)
    list(GET rowParts 2 label)

    set(line "| ${label}")
    foreach(cpu IN LISTS cpus)
      if(measured-${probe}-${cpu} STREQUAL "failed" OR measured-${baseline}-${cpu} STREQUAL "failed")
        math(EXPR failures "${failures} + 1")
        string(APPEND line " | failed | failed")
        continue()
      endif()

      string(REPLACE " " ";" programParts "${measured-${probe}-${cpu}}")
      list(GET programParts 0 programText)
      list(GET programParts 1 programRam)
      string(REPLACE " " ";" baseParts "${measured-${baseline}-${cpu}}")
      list(GET baseParts 0 baseText)
      list(GET baseParts 1 baseRam)
      math(EXPR costText "${programText} - ${baseText}")
      math(EXPR costRam "${programRam} - ${baseRam}")
      string(APPEND line " | ${costText} | ${costRam}")

      if(DEFINED ${limitPrefix}_${probe}_${cpu} AND costText GREATER ${limitPrefix}_${probe}_${cpu})
        message("LIMIT EXCEEDED: ${probe} on ${cpu}: ${costText} bytes of text, the limit is ${${limitPrefix}_${probe}_${cpu}}")
        math(EXPR failures "${failures} + 1")
      endif()
    endforeach()
    string(APPEND line " |")
    message("${line}")
  endforeach()

  if(failures GREATER 0)
    message(FATAL_ERROR "The ${name} size table has ${failures} failed programs or exceeded limits")
  endif()
endfunction()
