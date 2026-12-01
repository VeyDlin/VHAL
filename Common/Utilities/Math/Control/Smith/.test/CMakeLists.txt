# Host tests of the Smith predictor: a first-order nominal model with an optional integrator, a delay line of the model output, and a PID
# controller on the predicted output. The matched delay is checked against a PID on the undelayed model, bit for bit.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(../../../Filter/.test/CheckWikiSnippets.cmake ARGS Control/Smith.md)

vhal_check(../../../Filter/.test/CheckWikiSnippets.cmake ARGS Control/README.md)

vhal_size(size/Size.cmake)

vhal_fail(
  BuilderErrors
  INCLUDES
    shim
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
