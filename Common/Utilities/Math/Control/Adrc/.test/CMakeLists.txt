# Host tests of the ADRC block: the linear extended state observer and the proportional-derivative law, first and second order, float and
# double, closed loops against plants integrated in the test.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(../../../Filter/.test/CheckWikiSnippets.cmake ARGS Control/Adrc.md)

vhal_size(size/Size.cmake)

vhal_fail(
  BuilderErrors
  INCLUDES
    shim
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
