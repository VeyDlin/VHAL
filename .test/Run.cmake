# Runs the VHAL tests. test.cmd calls this script with cmake -P and passes its own arguments after the --.
#
# Usage: test.cmd [module labels] [-L kind] [-R regex] [-j N] [-V] [--list] [--sanitize | --thread-sanitize]
#   A word that does not start with '-' names modules: each one is a label, and the tests with any of the labels run.
#   -R may be given more than once: the expressions are joined with '|' and CTest receives one of them, so a choice of tests needs
#   no quoting of the '|' (cmd splits an unquoted '|'). Anything else that starts with '-' goes to CTest as it is.
#   --list prints the tests and runs nothing.
#   --sanitize builds the host tests with the address and undefined-behaviour sanitizers, in .test-build-sanitize, and makes a
#   sanitizer report fail its test. The configure stops when the compiler cannot build and run a sanitized program.
#   --thread-sanitize builds the tests marked THREADS with the thread sanitizer, in .test-build-thread-sanitize, and runs only them
#   unless -R names tests: a test that is not marked is not built. It cannot be given with --sanitize.
#
# The compiler is CXX when it is set, otherwise g++. It must be GCC 14 or newer. The build folder .test-build (or
# .test-build-sanitize) is configured once (Ninja when it is found). The executables of the selected host tests are built with -k
# so that one failing target does not hide the others, and CTest then runs the selected tests. A run builds nothing else. The
# script fails when the configure, the build or a test fails.

cmake_minimum_required(VERSION 3.25)

get_filename_component(vhalTestDir "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(vhalRoot "${vhalTestDir}/.." ABSOLUTE)

if(DEFINED ENV{CXX} AND NOT "$ENV{CXX}" STREQUAL "")
  set(vhalCxx "$ENV{CXX}")
else()
  set(vhalCxx "g++")
endif()

if(DEFINED ENV{ARM_CXX} AND NOT "$ENV{ARM_CXX}" STREQUAL "")
  set(vhalArmCxx "$ENV{ARM_CXX}")
else()
  set(vhalArmCxx "arm-none-eabi-g++")
endif()

if(DEFINED ENV{ARM_SIZE} AND NOT "$ENV{ARM_SIZE}" STREQUAL "")
  set(vhalArmSize "$ENV{ARM_SIZE}")
else()
  set(vhalArmSize "arm-none-eabi-size")
endif()

# The nm tool of the ARM objects is given by ARM_NM. When it is not set, the root project derives it from ARM_CXX.
set(vhalArmNm "")
if(DEFINED ENV{ARM_NM} AND NOT "$ENV{ARM_NM}" STREQUAL "")
  set(vhalArmNm "$ENV{ARM_NM}")
endif()

# The host compiler must report its version, and the version must be GCC 14 or newer.
execute_process(
  COMMAND "${vhalCxx}" -dumpfullversion
  RESULT_VARIABLE vhalCxxResult
  OUTPUT_VARIABLE vhalCxxVersion
  ERROR_QUIET
  OUTPUT_STRIP_TRAILING_WHITESPACE)

if(NOT vhalCxxResult EQUAL 0 OR NOT vhalCxxVersion MATCHES "^[0-9]+")
  message(FATAL_ERROR "The compiler \"${vhalCxx}\" does not report a GCC version with -dumpfullversion. Set CXX to a g++ of GCC 14 or newer.")
endif()

string(REGEX MATCH "^[0-9]+" vhalCxxMajor "${vhalCxxVersion}")
if(vhalCxxMajor LESS 14)
  message(FATAL_ERROR "The compiler \"${vhalCxx}\" is GCC ${vhalCxxVersion}. GCC 14 or newer is required. Set CXX to a g++ of GCC 14 or newer.")
endif()

# The arguments. CMAKE_ARGV0 to CMAKE_ARGV3 are cmake, -P, the script and the --; the test.cmd arguments follow.
set(vhalModules "")
set(vhalCtestArgs "")
set(vhalRegexes "")
set(vhalJobs "")
set(vhalList OFF)
set(vhalSanitize OFF)
set(vhalThreadSanitize OFF)
set(vhalPendingOption "")
set(vhalValueOptions -j -L -E -I -O --timeout)

math(EXPR vhalLastIndex "${CMAKE_ARGC} - 1")
set(vhalIndex 4)
while(vhalIndex LESS_EQUAL vhalLastIndex)
  set(vhalArg "${CMAKE_ARGV${vhalIndex}}")

  if(vhalPendingOption STREQUAL "-R")
    list(APPEND vhalRegexes "${vhalArg}")
    set(vhalPendingOption "")
  elseif(vhalPendingOption)
    list(APPEND vhalCtestArgs "${vhalArg}")
    if(vhalPendingOption STREQUAL "-j")
      set(vhalJobs "${vhalArg}")
    endif()
    set(vhalPendingOption "")
  elseif(vhalArg STREQUAL "--list")
    set(vhalList ON)
  elseif(vhalArg STREQUAL "--sanitize")
    set(vhalSanitize ON)
  elseif(vhalArg STREQUAL "--thread-sanitize")
    set(vhalThreadSanitize ON)
  elseif(vhalArg STREQUAL "-R")
    set(vhalPendingOption "-R")
  elseif(vhalArg MATCHES "^-j([0-9]+)$")
    set(vhalJobs "${CMAKE_MATCH_1}")
    list(APPEND vhalCtestArgs "${vhalArg}")
  elseif(vhalArg MATCHES "^-")
    list(APPEND vhalCtestArgs "${vhalArg}")
    if(vhalArg IN_LIST vhalValueOptions)
      set(vhalPendingOption "${vhalArg}")
    endif()
  elseif(NOT vhalArg STREQUAL "")
    list(APPEND vhalModules "${vhalArg}")
  endif()

  math(EXPR vhalIndex "${vhalIndex} + 1")
endwhile()

if(vhalPendingOption)
  message(FATAL_ERROR "test.cmd: ${vhalPendingOption} needs a value")
endif()

if(vhalSanitize AND vhalThreadSanitize)
  message(FATAL_ERROR "test.cmd: --sanitize and --thread-sanitize cannot be given together. The address and undefined-behaviour sanitizers and the thread sanitizer do not run in one program: give one of them, and run the other in a second command.")
endif()

if(vhalRegexes)
  string(REPLACE ";" "|" vhalRegexPattern "${vhalRegexes}")
  list(APPEND vhalCtestArgs -R "${vhalRegexPattern}")
endif()

if(vhalModules)
  string(REPLACE ";" "|" vhalModulePattern "${vhalModules}")
  list(APPEND vhalCtestArgs -L "^(${vhalModulePattern})$")
endif()

# The thread sanitizer runs the tests marked THREADS only, unless -R names the tests to run.
if(vhalThreadSanitize AND NOT vhalRegexes)
  list(APPEND vhalCtestArgs -L "^threads$")
endif()

# Each sanitizer build has its own folder, so a switch between them never rebuilds another one.
if(vhalSanitize)
  set(vhalBuildDir "${vhalRoot}/.test-build-sanitize")
elseif(vhalThreadSanitize)
  set(vhalBuildDir "${vhalRoot}/.test-build-thread-sanitize")
else()
  set(vhalBuildDir "${vhalRoot}/.test-build")
endif()

# The generator is chosen once, when the build folder is first configured. Ninja is used when it is on the PATH.
set(vhalGeneratorArgs "")
if(NOT EXISTS "${vhalBuildDir}/CMakeCache.txt")
  find_program(vhalNinja ninja)
  if(vhalNinja)
    list(APPEND vhalGeneratorArgs -G Ninja)
  elseif(WIN32)
    list(APPEND vhalGeneratorArgs -G "MinGW Makefiles")
  else()
    list(APPEND vhalGeneratorArgs -G "Unix Makefiles")
  endif()
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" ${vhalGeneratorArgs}
    -S "${vhalTestDir}"
    -B "${vhalBuildDir}"
    "-DCMAKE_CXX_COMPILER=${vhalCxx}"
    "-DVHAL_ARM_CXX=${vhalArmCxx}"
    "-DVHAL_ARM_SIZE=${vhalArmSize}"
    "-DVHAL_ARM_NM=${vhalArmNm}"
    "-DVHAL_SANITIZE=${vhalSanitize}"
    "-DVHAL_SANITIZE_THREAD=${vhalThreadSanitize}"
  RESULT_VARIABLE vhalConfigureResult)

if(NOT vhalConfigureResult EQUAL 0)
  message(FATAL_ERROR "The configure step failed. See the messages above.")
endif()

cmake_host_system_information(RESULT vhalCores QUERY NUMBER_OF_LOGICAL_CORES)
if(vhalJobs STREQUAL "")
  set(vhalJobs "${vhalCores}")
endif()

# CTest lists the tests that the arguments select. Only the test lines and the total are kept.
execute_process(
  COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${vhalBuildDir}" -N ${vhalCtestArgs}
  RESULT_VARIABLE vhalSelectResult
  OUTPUT_VARIABLE vhalSelectOutput
  ERROR_QUIET)

if(NOT vhalSelectResult EQUAL 0)
  message(FATAL_ERROR "CTest could not list the tests.")
endif()

string(REGEX MATCH "Total Tests: ([0-9]+)" vhalTotalLine "${vhalSelectOutput}")
set(vhalTestCount "${CMAKE_MATCH_1}")
if(vhalTestCount STREQUAL "" OR vhalTestCount EQUAL 0)
  message(FATAL_ERROR "No tests were found for the arguments. Run ./test.cmd --list to see the test names and labels.")
endif()

if(vhalList)
  string(REGEX MATCHALL "[^\n]*(  Test +#|Total Tests:)[^\n]*" vhalSelectLines "${vhalSelectOutput}")
  string(REPLACE ";" "\n" vhalSelectText "${vhalSelectLines}")
  message("${vhalSelectText}")
  return()
endif()

# The build keeps going past a failing target, so a build error in one module does not hide the tests of the others.
file(STRINGS "${vhalBuildDir}/CMakeCache.txt" vhalGeneratorLine REGEX "^CMAKE_GENERATOR:INTERNAL=")
if(vhalGeneratorLine MATCHES "Ninja")
  set(vhalKeepGoing "-k" "0")
else()
  set(vhalKeepGoing "-k")
endif()

# The configure lists the executable of each host test in HostTargets.txt, as <test name>=<target>. The selected host tests are the
# selected names of the listing above; a selected test without an entry needs no build, and the build covers the others only.
file(STRINGS "${vhalBuildDir}/HostTargets.txt" vhalHostTargetLines)

string(REGEX MATCHALL "Test +#[0-9]+: [^\r\n]+" vhalSelectedLines "${vhalSelectOutput}")
set(vhalSelectedNames "")
foreach(vhalSelectedLine IN LISTS vhalSelectedLines)
  string(REGEX REPLACE "^Test +#[0-9]+: " "" vhalSelectedName "${vhalSelectedLine}")
  list(APPEND vhalSelectedNames "${vhalSelectedName}")
endforeach()

set(vhalTargets "")
foreach(vhalHostTargetLine IN LISTS vhalHostTargetLines)
  string(FIND "${vhalHostTargetLine}" "=" vhalSeparator REVERSE)
  if(vhalSeparator LESS 0)
    continue()
  endif()

  string(SUBSTRING "${vhalHostTargetLine}" 0 ${vhalSeparator} vhalHostTestName)
  math(EXPR vhalTargetStart "${vhalSeparator} + 1")
  string(SUBSTRING "${vhalHostTargetLine}" ${vhalTargetStart} -1 vhalHostTarget)
  if(vhalHostTestName IN_LIST vhalSelectedNames)
    list(APPEND vhalTargets "${vhalHostTarget}")
  endif()
endforeach()
list(REMOVE_DUPLICATES vhalTargets)
list(LENGTH vhalTargets vhalTargetCount)

if(vhalTargetCount EQUAL 0)
  message("No host test is selected, so the build is skipped.")
  set(vhalBuildResult 0)
else()
  string(JOIN " " vhalTargetText ${vhalTargets})
  string(LENGTH "${vhalTargetText}" vhalTargetLength)

  # The Windows command line holds 32767 characters. A longer target list is replaced by a build of every target.
  set(vhalBuildTargets "")
  set(vhalRemoveAll OFF)
  if(vhalTargetLength GREATER 20000)
    set(vhalRemoveAll ON)
    message("Building all test executables: the selection names ${vhalTargetCount} of them, too many for one command line.")
  else()
    message("Building ${vhalTargetCount} test executables.")
    set(vhalBuildTargets --target ${vhalTargets})
  endif()

  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${vhalBuildDir}" --parallel "${vhalJobs}" ${vhalBuildTargets} -- ${vhalKeepGoing}
    RESULT_VARIABLE vhalBuildResult)
endif()

# A target that fails to build keeps the executable of an earlier build, and CTest would run that old one and pass. A successful
# build needs nothing more. After a build error, a dry run lists the targets that are still out of date: a target that did not build
# is among them, and its link step is listed as "Linking CXX executable <path>". The executable of each such selected test is
# removed, so CTest finds none and reports the test Not Run. A whole build checks every host test executable.
if(NOT vhalBuildResult EQUAL 0)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${vhalBuildDir}" ${vhalBuildTargets} -- -n
    OUTPUT_VARIABLE vhalDryRunText
    ERROR_QUIET)

  file(STRINGS "${vhalBuildDir}/HostTargetFiles.txt" vhalHostFileLines)
  set(vhalNotBuilt "")
  foreach(vhalHostFileLine IN LISTS vhalHostFileLines)
    string(FIND "${vhalHostFileLine}" "=" vhalFileSeparator)
    if(vhalFileSeparator LESS 0)
      continue()
    endif()

    string(SUBSTRING "${vhalHostFileLine}" 0 ${vhalFileSeparator} vhalHostFileName)
    math(EXPR vhalPathStart "${vhalFileSeparator} + 1")
    string(SUBSTRING "${vhalHostFileLine}" ${vhalPathStart} -1 vhalHostPath)
    if(NOT vhalRemoveAll AND NOT vhalHostFileName IN_LIST vhalSelectedNames)
      continue()
    endif()

    get_filename_component(vhalExeName "${vhalHostPath}" NAME)
    if(vhalDryRunText MATCHES "Linking [^\r\n]*[ /\\\\]${vhalExeName}([\r\n]|$)")
      file(REMOVE "${vhalHostPath}")
      list(APPEND vhalNotBuilt "${vhalHostFileName}")
    endif()
  endforeach()

  if(vhalNotBuilt)
    list(JOIN vhalNotBuilt ", " vhalNotBuiltText)
    message("These tests did not build, so their executables were removed and CTest reports them Not Run: ${vhalNotBuiltText}")
  endif()
endif()

execute_process(
  COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${vhalBuildDir}" --output-on-failure --no-tests=error ${vhalCtestArgs}
  RESULT_VARIABLE vhalTestResult)

# With a module filter, a build error in a module that is not selected does not count: the executable of a selected target that
# fails to build is removed after the build (above), so its test finds no executable, CTest reports it Not Run, and the run fails.
# Without a filter every target is needed, so a build error fails the run.
if(NOT vhalBuildResult EQUAL 0 AND vhalModules)
  message("The build reported errors (${vhalBuildResult}). Only the selected tests decide the result: a test whose executable is missing is Not Run.")
endif()

if(NOT vhalTestResult EQUAL 0 OR (NOT vhalBuildResult EQUAL 0 AND NOT vhalModules))
  message(FATAL_ERROR "The build (${vhalBuildResult}) or a test (${vhalTestResult}) failed. The failing tests are listed above.")
endif()
