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


# Fails the script when a linked image holds a forbidden symbol. VHAL_SIZE_FORBID is the list the test names with FORBID, for example
# abort and __throw_*: an item ending in * matches any symbol whose demangled name contains the text before the *, and any other item
# must be the whole demangled name. nm reads the image, and the failure names the image and the symbol. Does nothing when the list is empty.
function(vhalSizeCheckForbidden image)
  if(NOT DEFINED VHAL_SIZE_FORBID OR VHAL_SIZE_FORBID STREQUAL "")
    return()
  endif()

  execute_process(
    COMMAND "${VHAL_ARM_NM}" -C "${image}"
    RESULT_VARIABLE nmResult
    OUTPUT_VARIABLE nmOut
    ERROR_QUIET)
  if(NOT nmResult EQUAL 0)
    message(FATAL_ERROR "${VHAL_ARM_NM} could not read ${image}")
  endif()

  string(REPLACE "\r" "" nmOut "${nmOut}")
  string(REPLACE "\n" ";" nmLines "${nmOut}")
  get_filename_component(imageName "${image}" NAME)

  foreach(nmLine IN LISTS nmLines)
    if(NOT nmLine MATCHES "^[0-9a-fA-F]+ [A-Za-z] (.+)$")
      continue()
    endif()
    set(symbol "${CMAKE_MATCH_1}")

    foreach(item IN LISTS VHAL_SIZE_FORBID)
      if(item MATCHES "\\*$")
        string(REGEX REPLACE "\\*$" "" needle "${item}")
        string(FIND "${symbol}" "${needle}" needleAt)
        if(needleAt GREATER -1)
          message(FATAL_ERROR "SIZE FORBIDDEN: ${imageName} links ${symbol} (forbidden: ${item})")
        endif()
      elseif(symbol STREQUAL item)
        message(FATAL_ERROR "SIZE FORBIDDEN: ${imageName} links ${symbol} (forbidden: ${item})")
      endif()
    endforeach()
  endforeach()
endfunction()


# Sets resultVar to the linker name of an entry of an object: the defined symbol whose demangled name is entry, or entry followed by its
# parameter list. The raw and the demangled listings are read unsorted, so line i of one is line i of the other. Fails the script when
# the object defines no such symbol.
function(vhalSizeEntrySymbol resultVar object entry)
  execute_process(
    COMMAND "${VHAL_ARM_NM}" --no-sort --defined-only "${object}"
    RESULT_VARIABLE rawResult
    OUTPUT_VARIABLE rawOut
    ERROR_QUIET)
  execute_process(
    COMMAND "${VHAL_ARM_NM}" --no-sort --defined-only -C "${object}"
    RESULT_VARIABLE demResult
    OUTPUT_VARIABLE demOut
    ERROR_QUIET)
  if(NOT rawResult EQUAL 0 OR NOT demResult EQUAL 0)
    message(FATAL_ERROR "${VHAL_ARM_NM} could not read ${object}")
  endif()

  string(REPLACE "\r" "" rawOut "${rawOut}")
  string(REPLACE "\r" "" demOut "${demOut}")
  string(REPLACE "\n" ";" rawLines "${rawOut}")
  string(REPLACE "\n" ";" demLines "${demOut}")
  list(LENGTH rawLines count)
  list(LENGTH demLines demCount)
  if(NOT count EQUAL demCount)
    message(FATAL_ERROR "the nm listings of ${object} differ in length")
  endif()

  math(EXPR last "${count} - 1")
  if(count GREATER 0)
    foreach(index RANGE 0 ${last})
      list(GET demLines ${index} demLine)
      if(NOT demLine MATCHES "^[0-9a-fA-F]+ [A-Za-z] (.+)$")
        continue()
      endif()
      set(demName "${CMAKE_MATCH_1}")
      if(demName STREQUAL entry OR demName MATCHES "^${entry}\\(")
        list(GET rawLines ${index} rawLine)
        if(rawLine MATCHES "^[0-9a-fA-F]+ [A-Za-z] (.+)$")
          set(${resultVar} "${CMAKE_MATCH_1}" PARENT_SCOPE)
          return()
        endif()
      endif()
    endforeach()
  endif()

  message(FATAL_ERROR "${object} defines no entry ${entry}")
endfunction()


# Links objects into one image with the roots kept: each root is an entry symbol that the linker keeps (-u), so the code it reaches
# stays in the image. The objects are the arguments after the roots; flags are the compile flags of the CPU and the optimisation. Sets
# resultVar to "text ram" of the image, or fails the script when the link fails.
function(vhalSizeLinkRoots resultVar name flags roots)
  set(image "${VHAL_WORK_DIR}/${name}.elf")

  set(rootFlags "")
  foreach(root IN LISTS roots)
    list(APPEND rootFlags "-Wl,-u,${root}")
  endforeach()

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${flags} ${rootFlags} ${ARGN} -o "${image}" ${vhalSizeLinkFlags}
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


# Reads the text and the RAM (data plus bss) of a linked image with the size tool. Sets resultVar to "text ram". A failure of the size
# tool stops the script, because a missing reading would make the table wrong. The forbidden symbols of the test are checked first.
function(vhalSizeImage resultVar image)
  vhalSizeCheckForbidden("${image}")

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


# Pads a value with spaces on the right to the width, for the name column.
function(vhalSizePadRight resultVar value width)
  string(LENGTH "${value}" valueLength)
  math(EXPR padCount "${width} - ${valueLength}")
  set(padding "")
  if(padCount GREATER 0)
    string(REPEAT " " ${padCount} padding)
  endif()
  set(${resultVar} "${value}${padding}" PARENT_SCOPE)
endfunction()


# Pads a value with spaces on the left to the width, for the number columns.
function(vhalSizePadLeft resultVar value width)
  string(LENGTH "${value}" valueLength)
  math(EXPR padCount "${width} - ${valueLength}")
  set(padding "")
  if(padCount GREATER 0)
    string(REPEAT " " ${padCount} padding)
  endif()
  set(${resultVar} "${padding}${value}" PARENT_SCOPE)
endfunction()


# Prints one row of a linked table: the name in 22 columns, then text and ram in 8 columns each.
function(vhalSizeRow name text ram)
  vhalSizePadRight(nameCell "${name}" 22)
  vhalSizePadLeft(textCell "${text}" 8)
  vhalSizePadLeft(ramCell "${ram}" 8)
  message("${nameCell} ${textCell} ${ramCell}")
endfunction()


# Links one image of a linked table: the entry and the source are built under the flags and the include flags, and the two objects are
# linked with the linker flags of the frame. Sets resultVar to "text ram" of the image, or fails the script when a step fails.
function(vhalSizeLinkImage resultVar name flags includes entry source)
  set(entryObject "${VHAL_WORK_DIR}/entry-${name}.o")
  set(object "${VHAL_WORK_DIR}/${name}.o")
  set(image "${VHAL_WORK_DIR}/${name}.elf")

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${flags} ${includes} -c -o "${entryObject}" "${entry}"
    RESULT_VARIABLE entryResult
    ERROR_VARIABLE entryErr
    OUTPUT_QUIET)
  if(NOT entryResult EQUAL 0)
    message("${entryErr}")
    message(FATAL_ERROR "BUILD FAILED: the entry for ${name}")
  endif()

  execute_process(
    COMMAND "${VHAL_ARM_CXX}" ${flags} ${includes} -c -o "${object}" "${source}"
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


# Measures a linked table. Each probe of sizeDir (a .cpp named with its configuration: m4_ hard float, m4s_ soft float, m0_ soft float) is
# linked with the entry source, and its row is the image minus the image of the same entry linked with the baseline source under the same
# flags, so the row is the cost of the probe and the shared code it reaches, and not of the entry. Text is the flash cost, and RAM is the
# data plus bss. Prints the header and one row per probe, and fails the script when a probe does not build. The arguments are the entry and
# the baseline sources, the probe folder, the include flags, and the flags of the three configurations.
function(vhalSizeLinkedTable entryMain entryBaseline sizeDir includes hardFlags softFlags m0Flags)
  vhalSizeLinkImage(baselineM4Hard "baseline-m4hard" "${hardFlags}" "${includes}" "${entryMain}" "${entryBaseline}")
  vhalSizeLinkImage(baselineM4Soft "baseline-m4soft" "${softFlags}" "${includes}" "${entryMain}" "${entryBaseline}")
  vhalSizeLinkImage(baselineM0 "baseline-m0" "${m0Flags}" "${includes}" "${entryMain}" "${entryBaseline}")

  vhalSizeRow(probe text ram)

  file(GLOB probeSources "${sizeDir}/*.cpp")
  list(SORT probeSources)

  foreach(source IN LISTS probeSources)
    get_filename_component(name "${source}" NAME_WE)

    if(name MATCHES "^m4_")
      set(flags "${hardFlags}")
      set(baseline "${baselineM4Hard}")
    elseif(name MATCHES "^m4s_")
      set(flags "${softFlags}")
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

    vhalSizeLinkImage(measured "${name}" "${flags}" "${includes}" "${entryMain}" "${source}")
    string(REPLACE " " ";" measuredFields "${measured}")
    list(GET measuredFields 0 measuredText)
    list(GET measuredFields 1 measuredRam)
    math(EXPR text "${measuredText} - ${baseText}")
    math(EXPR ram "${measuredRam} - ${baseRam}")
    vhalSizeRow("${name}" "${text}" "${ram}")
  endforeach()
endfunction()
