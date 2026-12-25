# Host tests of the command line: the parser, the editing, the history, the completion, the help, the arguments, the modules and
# the long commands, with the builder error snippets of its rules.

vhal_test(
  GLOB Test*.cpp EXCEPT TestCommandRing.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  OPTIONS -pthread
  LIBS -pthread)

# The ring test starts a producer and a consumer thread.
vhal_test(
  TestCommandRing.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${CMAKE_CURRENT_SOURCE_DIR}"
  OPTIONS -pthread
  LIBS -pthread
  THREADS)

vhal_fail(
  BuilderErrors
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
