# Runs the unit tests of the Python tools of the zephyr folder. The first candidate that is Python 3.10 or newer runs them, with -I so that
# no environment variable or script folder changes what is imported. Without such a Python the test prints VHAL_SKIP and passes.
cmake_minimum_required(VERSION 3.25)

set(vhalPythonCandidates python python3 py)
set(vhalPython "")

foreach(candidate IN LISTS vhalPythonCandidates)
  execute_process(
    COMMAND "${candidate}" -I -c "import sys; sys.exit(0 if sys.version_info >= (3, 10) else 1)"
    RESULT_VARIABLE vhalPythonResult
    OUTPUT_QUIET
    ERROR_QUIET)

  if(vhalPythonResult EQUAL 0)
    set(vhalPython "${candidate}")
    break()
  endif()
endforeach()

if(vhalPython STREQUAL "")
  message(STATUS "VHAL_SKIP: Python 3.10 or newer not found")
  return()
endif()

execute_process(
  COMMAND "${vhalPython}" -I -m unittest discover -s "${CMAKE_CURRENT_LIST_DIR}" -p "test_*.py" -v
  RESULT_VARIABLE vhalUnitResult)

if(NOT vhalUnitResult EQUAL 0)
  message(FATAL_ERROR "The unit tests of zephyr/.test failed with ${vhalUnitResult}")
endif()
