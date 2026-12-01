# Host tests of the discrete state-space block: the recurrence, the feedback and reference laws and the gain setters, on float and double.
# The refusal snippets of the BuilderErrors folder must fail with their messages. CheckWikiSnippets.cmake compiles the C++ blocks of
# the page StateSpace.md of the Control folder.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(
  BuilderErrors
  INCLUDES
    shim
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(../../../Filter/.test/CheckWikiSnippets.cmake ARGS Control/StateSpace.md)

vhal_size(size/Size.cmake)
