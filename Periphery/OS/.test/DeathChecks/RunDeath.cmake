# Builds one program of DeathChecks, runs it, and expects it to stop with the message of its first line ("// expect: <text>"). A run that
# returns normally fails the check, and so does a stop without the message. The program is linked with the threads library. The inputs
# are VHAL_CXX (the compiler), VHAL_WORK_DIR (a folder for the executable) and VHAL_EXTRA_INCLUDES (the include roots). The last argument
# is the program's name without .cpp.
cmake_minimum_required(VERSION 3.25)

math(EXPR lastArgIndex "${CMAKE_ARGC} - 1")
set(program "${CMAKE_ARGV${lastArgIndex}}")
set(source "${CMAKE_CURRENT_LIST_DIR}/${program}.cpp")

file(STRINGS "${source}" firstLine LIMIT_COUNT 1)
if(NOT firstLine MATCHES "^// expect: (.+)$")
  message(FATAL_ERROR "${program}.cpp has no \"// expect:\" line first")
endif()
set(expected "${CMAKE_MATCH_1}")

file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")
set(exe "${VHAL_WORK_DIR}/${program}")
if(WIN32)
  string(APPEND exe ".exe")
endif()

set(includeArgs "")
foreach(extraRoot IN LISTS VHAL_EXTRA_INCLUDES)
  list(APPEND includeArgs -I "${extraRoot}")
endforeach()

execute_process(
  COMMAND "${VHAL_CXX}" -std=c++23 -Wall -Wextra -Werror -pthread
    ${includeArgs}
    -o "${exe}" "${source}"
  RESULT_VARIABLE buildResult
  ERROR_VARIABLE buildErr)
if(NOT buildResult EQUAL 0)
  message(FATAL_ERROR "BUILD FAILED: ${program}\n${buildErr}")
endif()

execute_process(
  COMMAND "${exe}"
  RESULT_VARIABLE runResult
  OUTPUT_VARIABLE runOut
  ERROR_VARIABLE runErr
  TIMEOUT 60)

if(runResult STREQUAL "0")
  message(FATAL_ERROR "${program} returned normally: it must stop with: ${expected}")
endif()

string(FIND "${runErr}${runOut}" "${expected}" messagePosition)
if(messagePosition EQUAL -1)
  message(FATAL_ERROR "${program} stopped (${runResult}) without the message: ${expected}")
endif()

message("${program}: stopped with the message")
