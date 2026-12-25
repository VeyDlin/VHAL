# Compiles the literal forms of a BLE UUID to an object and fails when the object holds the text of the UUID: a literal is read by the
# compiler, so only its bytes may remain in the image. UuidTextControl.cpp keeps the text, and the check fails unless the search finds it
# there, so a search that finds nothing cannot pass by accident. The inputs are VHAL_CXX (the host compiler), VHAL_ROOT and VHAL_WORK_DIR.
cmake_minimum_required(VERSION 3.25)

get_filename_component(checkDir "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}")

set(includeFlags
  -I "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
  -I "${VHAL_ROOT}/Periphery"
  -I "${VHAL_ROOT}/Common")

function(CompileUnit source object)
  execute_process(
    COMMAND "${VHAL_CXX}" -std=c++23 -c -Os -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections -Wall -Wextra -Werror
      ${includeFlags} "${source}" -o "${object}"
    RESULT_VARIABLE compileResult
    ERROR_VARIABLE compileErrors)
  if(NOT compileResult EQUAL 0)
    message(FATAL_ERROR "${source} does not compile: ${compileErrors}")
  endif()
endfunction()

set(usedObject "${VHAL_WORK_DIR}/UuidLiteralUse.o")
set(controlObject "${VHAL_WORK_DIR}/UuidTextControl.o")
CompileUnit("${checkDir}/UuidLiteralUse.cpp" "${usedObject}")
CompileUnit("${checkDir}/UuidTextControl.cpp" "${controlObject}")

# The text "6E400002" as bytes, in hexadecimal, in upper case and in lower case: the first eight characters of the sample UUID.
set(upperText "3645343030303032")
set(lowerText "3665343030303032")

file(READ "${usedObject}" usedHex HEX)
foreach(text IN ITEMS "${upperText}" "${lowerText}")
  string(FIND "${usedHex}" "${text}" foundAt)
  if(NOT foundAt EQUAL -1)
    message(FATAL_ERROR "the object of the literal forms holds the text of the UUID (${text} at hex digit ${foundAt})")
  endif()
endforeach()

file(READ "${controlObject}" controlHex HEX)
string(FIND "${controlHex}" "${upperText}" controlAt)
if(controlAt EQUAL -1)
  message(FATAL_ERROR "the control object does not hold the text, so the search cannot be trusted")
endif()

message(STATUS "the literal forms hold no text of the UUID, the control holds it")
