# Measures the HTTP server probe for a Cortex-M4 target. The probe is compiled with the ARM compiler to an object file, and the size tool
# reads its text, data and bss: the row is the code the server reaches and the server object's storage. The listener is declared and
# not defined in the probe, so no link is needed for the row. The image is linked with the probe's entry kept, so the FORBID symbols of
# the test are checked on code the server reaches. The script prints the VHAL_SKIP marker and returns when the ARM compiler is absent
# or older than GCC 14, or the size tool is absent.
cmake_minimum_required(VERSION 3.25)

set(sizeDir "${CMAKE_CURRENT_LIST_DIR}")
include("${VHAL_ROOT}/.test/VhalSize.cmake")

vhalSizeToolchainVersion(armVersion)
if(armVersion STREQUAL "")
  message("VHAL_SKIP: ${VHAL_ARM_CXX} is absent or older than GCC 14: the HTTP server size was not run")
  return()
endif()

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

vhalSizeFloatFlags(probeFloatFlags cortex-m4)
set(probeFlags -std=gnu++23 -mcpu=cortex-m4 -mthumb ${probeFloatFlags} -fno-rtti -fno-exceptions -Os -Wall -Wextra -Werror)
set(probeIncludes
  -I "${sizeDir}/shim"
  -I "${VHAL_ROOT}/Common"
  -I "${VHAL_ROOT}/Periphery")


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


# Prints one row of the table: the name in 22 columns, then text, data and bss in 8 columns each.
function(sizeRow name text data bss)
  sizePadRight(nameCell "${name}" 22)
  sizePadLeft(textCell "${text}" 8)
  sizePadLeft(dataCell "${data}" 8)
  sizePadLeft(bssCell "${bss}" 8)
  message("${nameCell} ${textCell} ${dataCell} ${bssCell}")
endfunction()


set(probeSource "${sizeDir}/ServerOneRoute.cpp")
set(probeObject "${VHAL_WORK_DIR}/ServerOneRoute.o")

execute_process(
  COMMAND "${VHAL_ARM_CXX}" ${probeFlags} ${probeIncludes} -c -o "${probeObject}" "${probeSource}"
  RESULT_VARIABLE buildResult
  ERROR_VARIABLE buildErr
  OUTPUT_QUIET)
if(NOT buildResult EQUAL 0)
  message("${buildErr}")
  message(FATAL_ERROR "BUILD FAILED: ServerOneRoute")
endif()

execute_process(
  COMMAND "${VHAL_ARM_SIZE}" --format=berkeley "${probeObject}"
  RESULT_VARIABLE sizeResult
  OUTPUT_VARIABLE sizeOut
  ERROR_QUIET)
if(NOT sizeResult EQUAL 0)
  message(FATAL_ERROR "${VHAL_ARM_SIZE} could not read ${probeObject}")
endif()

string(REPLACE "\r" "" sizeOut "${sizeOut}")
string(STRIP "${sizeOut}" sizeOut)
string(REGEX MATCH "[^\n]*$" lastLine "${sizeOut}")
string(STRIP "${lastLine}" lastLine)
string(REGEX REPLACE "[ \t]+" ";" fields "${lastLine}")
list(GET fields 0 text)
list(GET fields 1 data)
list(GET fields 2 bss)

message("HTTP server, one GET route, -Os for Cortex-M4 (text, data, bss):")
sizeRow(probe text data bss)
sizeRow(ServerOneRoute "${text}" "${data}" "${bss}")

# The server with one HTTP route and one WebSocket route: the upgrade, the session pool and the loop that steps the sessions.
set(webSocketProbeSource "${sizeDir}/ServerWebSocketRoute.cpp")
set(webSocketProbeObject "${VHAL_WORK_DIR}/ServerWebSocketRoute.o")

execute_process(
  COMMAND "${VHAL_ARM_CXX}" ${probeFlags} ${probeIncludes} -c -o "${webSocketProbeObject}" "${webSocketProbeSource}"
  RESULT_VARIABLE webSocketBuildResult
  ERROR_VARIABLE webSocketBuildErr
  OUTPUT_QUIET)
if(NOT webSocketBuildResult EQUAL 0)
  message("${webSocketBuildErr}")
  message(FATAL_ERROR "BUILD FAILED: ServerWebSocketRoute")
endif()

execute_process(
  COMMAND "${VHAL_ARM_SIZE}" --format=berkeley "${webSocketProbeObject}"
  RESULT_VARIABLE webSocketSizeResult
  OUTPUT_VARIABLE webSocketSizeOut
  ERROR_QUIET)
if(NOT webSocketSizeResult EQUAL 0)
  message(FATAL_ERROR "${VHAL_ARM_SIZE} could not read ${webSocketProbeObject}")
endif()

string(REPLACE "\r" "" webSocketSizeOut "${webSocketSizeOut}")
string(STRIP "${webSocketSizeOut}" webSocketSizeOut)
string(REGEX MATCH "[^\n]*$" webSocketLastLine "${webSocketSizeOut}")
string(STRIP "${webSocketLastLine}" webSocketLastLine)
string(REGEX REPLACE "[ \t]+" ";" webSocketFields "${webSocketLastLine}")
list(GET webSocketFields 0 webSocketText)
list(GET webSocketFields 1 webSocketData)
list(GET webSocketFields 2 webSocketBss)

message("HTTP server, one GET route and one WebSocket route, -Os for Cortex-M4 (text, data, bss):")
sizeRow(ServerWebSocketRoute "${webSocketText}" "${webSocketData}" "${webSocketBss}")

# The image: the probe is linked with its entry kept and SizeMain.cpp, and the forbidden symbols of the test are checked on it.
set(mainObject "${VHAL_WORK_DIR}/SizeMain.o")
execute_process(
  COMMAND "${VHAL_ARM_CXX}" ${probeFlags} ${probeIncludes} -c -o "${mainObject}" "${sizeDir}/SizeMain.cpp"
  RESULT_VARIABLE mainResult
  ERROR_VARIABLE mainErr
  OUTPUT_QUIET)
if(NOT mainResult EQUAL 0)
  message("${mainErr}")
  message(FATAL_ERROR "BUILD FAILED: SizeMain")
endif()

vhalSizeEntrySymbol(entrySymbol "${probeObject}" ProbeRun)
vhalSizeLinkRoots(imageSize "ServerOneRoute" "-Os;-mcpu=cortex-m4;-mthumb;${probeFloatFlags}" "${entrySymbol}"
  "${VHAL_WORK_DIR}/SizeMain.o" "${probeObject}")

vhalSizeEntrySymbol(webSocketEntrySymbol "${webSocketProbeObject}" ProbeRun)
vhalSizeLinkRoots(webSocketImageSize "ServerWebSocketRoute" "-Os;-mcpu=cortex-m4;-mthumb;${probeFloatFlags}" "${webSocketEntrySymbol}"
  "${VHAL_WORK_DIR}/SizeMain.o" "${webSocketProbeObject}")
