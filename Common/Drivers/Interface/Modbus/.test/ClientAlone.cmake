# The client alone: a translation unit that includes a description and the Modbus remote compiles with the host include roots only, and
# it reaches no System header. A folder with a System/System.h that stops with #error comes first on the include path, so an include
# of System/System.h by any header of the client fails the build. The inputs are VHAL_CXX (the host compiler), VHAL_ROOT and
# VHAL_WORK_DIR.
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${VHAL_WORK_DIR}")
file(MAKE_DIRECTORY "${VHAL_WORK_DIR}/nosystem/System")

file(WRITE "${VHAL_WORK_DIR}/nosystem/System/System.h"
  "#error \"a client translation unit reaches System/System.h\"\n")

set(probe "${VHAL_WORK_DIR}/ClientAloneProbe.cpp")
file(WRITE "${probe}"
  "#include <Drivers/Interface/Modbus/ModbusRemote.h>\n"
  "#include <Utilities/Data/RegisterMap/RegisterMapRemote.h>\n"
  "#include \"${VHAL_ROOT}/Common/Drivers/Interface/Modbus/.test/MotorDescription.h\"\n"
  "\n"
  "int main() {\n"
  "\treturn 0;\n"
  "}\n")

execute_process(
  COMMAND "${VHAL_CXX}" -std=c++23 -Wall -Wextra -Werror
    -I "${VHAL_WORK_DIR}/nosystem"
    -I "${VHAL_ROOT}/Common"
    -c -o "${VHAL_WORK_DIR}/ClientAloneProbe.o" "${probe}"
  RESULT_VARIABLE compileResult
  OUTPUT_VARIABLE compileOut
  ERROR_VARIABLE compileErr)

if(NOT compileResult EQUAL 0)
  message("${compileOut}${compileErr}")
  message(FATAL_ERROR "THE CLIENT DOES NOT COMPILE WITH THE HOST INCLUDE ROOTS ONLY, OR REACHES System/System.h")
endif()

message("the client compiles with the host include roots only, and reaches no System header")
